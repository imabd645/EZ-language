#include <set>
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <cstdlib>
#include <csignal>
#include <algorithm>
#include <filesystem>
#include "utils/EzLibPath.h"
#include "utils/DllResolver.h"
#include "runtime/Value.h"
#include "gc/CycleCollector.h"
#include "eventloop/EventLoop.h"
#include "lexer/Lexer.h"
#include "parser/Parser.h"
#include "ast/ASTArena.h"
#include "typechecker/TypeChecker.h"
#include "vm/BytecodeVM.h"
#include "compiler/BytecodeCompiler.h"
#include "bytecode/serializer/BytecodeSerializer.h"
#include "utils/VersionPragma.h"
#include "cli/PackageManager.h"
#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <unistd.h>
#else
#include <unistd.h>
#endif
#include <cstdint>


#include "cli/CLI.h"

// Forward declaration — findDependencies and bundleDirectoryPackage are mutually recursive.
void findDependencies(const std::string& filePath, std::set<std::string>& visited,
                      std::vector<std::pair<std::string, std::string>>& filesToPack,
                      const std::string& baseDir);
void bundleDirectoryPackage(const std::string& dirPath,
                            std::set<std::string>& visited,
                            std::vector<std::pair<std::string, std::string>>& filesToPack,
                            const std::string& baseDir);

/**
 * Shared helper: scan `source` (the text of `fileDir`-based file) for `use`
 * statements and recursively call findDependencies / bundleDirectoryPackage
 * for every resolved path.
 *
 * Both findDependencies and bundleFile used to contain an identical copy of
 * this loop, which could drift out of sync.  This single implementation is
 * called from both places.
 */
static void resolveAndBundleUseStatements(
        const std::string& source,
        const std::string& fileDir,
        const std::string& baseDir,
        std::set<std::string>& visited,
        std::vector<std::pair<std::string, std::string>>& filesToPack)
{
    std::string ezlibBase = ezLibBase();
    std::string localLibBase = "lib/";
    std::string appLibBase = fileDir + "/lib/";

    Lexer lexer(source, fileDir);
    auto tokens = lexer.tokenize();
    for (size_t i = 0; i < tokens.size(); i++) {
        if (tokens[i].type == TokenType::USE && i + 1 < tokens.size() &&
            tokens[i+1].type == TokenType::STRING) {
            std::string usePath;
            try { usePath = std::get<std::string>(tokens[i+1].literal); } catch(...) { continue; }

            // Build search paths matching compiler resolution order:
            // 1. Relative to importing file's directory (compiler Step 0)
            // 2. Exact path as typed
            // 3. project-local lib/ (cwd and app dir), then global ezlib
            std::vector<std::string> searchPaths = {
                fileDir + "/" + usePath,
                fileDir + "/" + usePath + ".ez",
                usePath,
                usePath + ".ez",
                localLibBase + usePath,
                localLibBase + usePath + ".ez",
                localLibBase + usePath + "/" + usePath + ".ez",
                localLibBase + usePath + "/main.ez",
                appLibBase + usePath,
                appLibBase + usePath + ".ez",
                appLibBase + usePath + "/" + usePath + ".ez",
                appLibBase + usePath + "/main.ez",
                ezlibBase + usePath,
                ezlibBase + usePath + ".ez",
                ezlibBase + usePath + "/" + usePath + ".ez",
                ezlibBase + usePath + "/main.ez"
            };

            bool found = false;
            for (const auto& sp : searchPaths) {
                if (std::filesystem::exists(sp) && !std::filesystem::is_directory(sp)) {
                    findDependencies(sp, visited, filesToPack, baseDir);
                    found = true;
                    break;
                }
            }

            // If not found as a single file, check if it's a directory package
            // and bundle ALL .ez files in it recursively.
            if (!found) {
                std::vector<std::string> dirCandidates = {
                    fileDir + "/" + usePath,
                    usePath,
                    localLibBase + usePath,
                    appLibBase + usePath,
                    ezlibBase + usePath
                };
                for (const auto& dirPath : dirCandidates) {
                    if (std::filesystem::exists(dirPath) && std::filesystem::is_directory(dirPath)) {
                        bundleDirectoryPackage(dirPath, visited, filesToPack, baseDir);
                        break;
                    }
                }
            }
        }
    }
}

/**
 * Recursively walks a library directory and bundles every .ez file it contains
 * into the VFS, then follows each file's own `use` statements via
 * findDependencies.  This ensures that a directory-style package (e.g.
 * lib/http/) has ALL its source files available at runtime, not just the
 * single entry point that `use "http"` resolves to.
 */
void bundleDirectoryPackage(const std::string& dirPath,
                            std::set<std::string>& visited,
                            std::vector<std::pair<std::string, std::string>>& filesToPack,
                            const std::string& baseDir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (auto& entry : fs::recursive_directory_iterator(dirPath, ec)) {
        if (ec) break;
        if (!entry.is_regular_file()) continue;
        std::string ext = entry.path().extension().string();
        if (ext != ".ez") continue;

        std::string fullPath = entry.path().string();
        std::replace(fullPath.begin(), fullPath.end(), '\\', '/');

        // findDependencies handles deduplication via `visited`, VFS name
        // computation, and transitive dependency crawling.
        findDependencies(fullPath, visited, filesToPack, baseDir);
    }
}

void findDependencies(const std::string& filePath, std::set<std::string>& visited, std::vector<std::pair<std::string, std::string>>& filesToPack, const std::string& baseDir) {
    std::string normalizedPath = filePath;
    std::replace(normalizedPath.begin(), normalizedPath.end(), '\\', '/');
    
    if (visited.count(normalizedPath)) return;
    visited.insert(normalizedPath);
    
    std::ifstream file(normalizedPath, std::ios::binary);
    if (!file.is_open()) return;
    
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string content = buffer.str();
    
    // Validate transitive dependencies before scanning their syntax or writing output.
    std::string requirement, error;
    if (!ezver::checkSource(content, normalizedPath, requirement, error))
        throw ezver::VersionError(error);

    // Determine vfsName
    std::string vfsName;
    std::string normalizedBase = baseDir;
    std::replace(normalizedBase.begin(), normalizedBase.end(), '\\', '/');
    
    if (normalizedPath.find(normalizedBase) == 0) {
        vfsName = normalizedPath.substr(normalizedBase.length() + 1);
    } else {
        vfsName = normalizedPath; // e.g. C:/ezlib/...
    }
    
    // If it's the main file being passed directly, skip adding it here (handled in bundleFile)
    if (vfsName != "__main_skip__") {
        filesToPack.push_back({vfsName, content});
        std::cout << "  -> Packed " << vfsName << " (" << content.length() << " bytes)\n";
    }
    
    // Compute the directory of the CURRENT file for relative resolution
    std::string fileDir = normalizedPath;
    size_t lastSlash = fileDir.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
        fileDir = fileDir.substr(0, lastSlash);
    } else {
        fileDir = ".";
    }

    // Delegate to the shared helper so the resolution logic is in one place.
    resolveAndBundleUseStatements(content, fileDir, baseDir, visited, filesToPack);
}

#pragma pack(push, 1)
struct EZ_ICONDIR {
    uint16_t idReserved;
    uint16_t idType;
    uint16_t idCount;
};
struct EZ_ICONDIRENTRY {
    uint8_t bWidth;
    uint8_t bHeight;
    uint8_t bColorCount;
    uint8_t bReserved;
    uint16_t wPlanes;
    uint16_t wBitCount;
    uint32_t dwBytesInRes;
    uint32_t dwImageOffset;
};
struct EZ_GRPICONDIR {
    uint16_t idReserved;
    uint16_t idType;
    uint16_t idCount;
};
struct EZ_GRPICONDIRENTRY {
    uint8_t bWidth;
    uint8_t bHeight;
    uint8_t bColorCount;
    uint8_t bReserved;
    uint16_t wPlanes;
    uint16_t wBitCount;
    uint32_t dwBytesInRes;
    uint16_t nID;
};
#pragma pack(pop)

#ifdef _WIN32
bool injectIcon(const std::string& exePath, const std::string& iconPath) {
    std::ifstream file(iconPath, std::ios::binary | std::ios::ate);
    if (!file.is_open()) return false;
    std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> icoData(size);
    if (!file.read((char*)icoData.data(), size)) return false;

    if (size < sizeof(EZ_ICONDIR)) { std::cerr << "Icon error: too small\n"; return false; }
    EZ_ICONDIR* dir = (EZ_ICONDIR*)icoData.data();
    if (dir->idReserved != 0 || dir->idType != 1) { std::cerr << "Icon error: invalid header\n"; return false; }

    HANDLE hUpdate = BeginUpdateResourceA(exePath.c_str(), false);
    if (hUpdate == NULL) { std::cerr << "Icon error: BeginUpdateResourceA failed (" << GetLastError() << ")\n"; return false; }

    std::vector<uint8_t> grpData(sizeof(EZ_GRPICONDIR) + dir->idCount * sizeof(EZ_GRPICONDIRENTRY));
    EZ_GRPICONDIR* grpDir = (EZ_GRPICONDIR*)grpData.data();
    grpDir->idReserved = 0;
    grpDir->idType = 1;
    grpDir->idCount = dir->idCount;

    EZ_GRPICONDIRENTRY* grpEntries = (EZ_GRPICONDIRENTRY*)(grpData.data() + sizeof(EZ_GRPICONDIR));
    EZ_ICONDIRENTRY* entries = (EZ_ICONDIRENTRY*)(icoData.data() + sizeof(EZ_ICONDIR));

    for (int i = 0; i < dir->idCount; ++i) {
        grpEntries[i].bWidth = entries[i].bWidth;
        grpEntries[i].bHeight = entries[i].bHeight;
        grpEntries[i].bColorCount = entries[i].bColorCount;
        grpEntries[i].bReserved = entries[i].bReserved;
        grpEntries[i].wPlanes = entries[i].wPlanes;
        grpEntries[i].wBitCount = entries[i].wBitCount;
        grpEntries[i].dwBytesInRes = entries[i].dwBytesInRes;
        grpEntries[i].nID = i + 1; // Resource ID starting at 1

        uint8_t* imageData = icoData.data() + entries[i].dwImageOffset;
        UpdateResourceA(hUpdate, RT_ICON, MAKEINTRESOURCEA(i + 1), MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL), imageData, entries[i].dwBytesInRes);
    }

    UpdateResourceA(hUpdate, RT_GROUP_ICON, MAKEINTRESOURCEA(1), MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL), grpData.data(), grpData.size());
    if (!EndUpdateResourceA(hUpdate, false)) {
        std::cerr << "Icon error: EndUpdateResourceA failed (" << GetLastError() << ")\n";
        return false;
    }
    return true;
}
#else
bool injectIcon(const std::string& exePath, const std::string& iconPath) {
    std::cerr << "Warning: Custom icon injection is only supported on Windows.\n";
    return false;
}
#endif

bool bundleFile(const std::string& entryScript, const std::string& outputExe, bool isGui, const std::string& iconPath,
                const BundleDllOptions& dll) {
    char exePath[4096];
    bool hasPath = false;
#ifdef _WIN32
    hasPath = GetModuleFileNameA(NULL, exePath, 4096) != 0;
#elif defined(__APPLE__)
    uint32_t pathBufSize = 4096;
    if (_NSGetExecutablePath(exePath, &pathBufSize) == 0) {
        hasPath = true;
    }
#else
    ssize_t count = readlink("/proc/self/exe", exePath, 4096);
    if (count > 0) {
        exePath[count] = '\0';
        hasPath = true;
    }
#endif
    if (!hasPath) {
        std::cerr << "Error: Could not determine executable path." << std::endl;
        return false;
    }
    
    std::ifstream entryFile(entryScript, std::ios::binary);
    if (!entryFile.is_open()) {
        std::cerr << "Error: Could not open entry script '" << entryScript << "'" << std::endl;
        return false;
    }
    
    std::cout << "Packaging " << entryScript << " into " << outputExe << "..." << std::endl;
    
    std::vector<std::pair<std::string, std::string>> filesToPack;
    
    // 1. Pack main script
    std::stringstream buffer;
    buffer << entryFile.rdbuf();
    {
        // The bundle embeds THIS interpreter, so a `#ez-version` requirement it
        // cannot meet would only fail later, on the end user's machine.
        std::string req, verr;
        if (!ezver::checkSource(buffer.str(), entryScript, req, verr)) {
            std::cerr << "Error: " << verr << std::endl;
            return false;
        }
    }
    filesToPack.push_back({"__main__.ez", buffer.str()});
    std::cout << "  -> Packed __main__.ez (" << buffer.str().length() << " bytes)\n";
    
    std::string baseDir = exePath;
    size_t lastSlash = baseDir.find_last_of("\\/");
    if (lastSlash != std::string::npos) {
        baseDir = baseDir.substr(0, lastSlash);
    }
    
    // 2. Discover and pack dependencies recursively
    std::set<std::string> visited;
    // Mark main script as visited so we don't pack it twice
    std::string normalizedMain = entryScript;
    std::replace(normalizedMain.begin(), normalizedMain.end(), '\\', '/');
    visited.insert(normalizedMain);
    
    // Compute the entry script's directory for relative resolution
    std::string entryDir = normalizedMain;
    size_t entryLastSlash = entryDir.find_last_of("/\\");
    if (entryLastSlash != std::string::npos) {
        entryDir = entryDir.substr(0, entryLastSlash);
    } else {
        entryDir = ".";
    }

    // Use the shared helper so dependency resolution stays in one place.
    try {
        resolveAndBundleUseStatements(buffer.str(), entryDir, baseDir, visited, filesToPack);
    } catch (const ezver::VersionError& error) {
        std::cerr << "VersionError: " << error.what() << std::endl;
        return false;
    }
    
    // 2b. Native libraries. Every string literal in the packed sources that
    // names a shared library (foo.dll, libfoo.so.1 ...) is a candidate, which
    // also catches fallback lists such as ["sqlite3.dll", "winsqlite3.dll"].
    // Names that exist nowhere we search are system libraries (user32.dll ...)
    // and are left to the OS loader.
    {
        namespace fs = std::filesystem;
        std::set<std::string> seenLibs;
        std::vector<std::pair<std::string, std::string>> dllFiles; // basename -> path
        auto lowerBase = [](const std::string& p) {
            std::string b = fs::path(p).filename().string();
            std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            return b;
        };

        // Explicit --dll files: always embedded, and must exist.
        for (const auto& f : dll.extraDlls) {
            if (!fs::is_regular_file(f)) {
                std::cerr << "Error: --dll file '" << f << "' not found." << std::endl;
                return false;
            }
            if (seenLibs.insert(lowerBase(f)).second)
                dllFiles.push_back({fs::path(f).filename().string(), f});
        }

        // Names the program loads.
        std::vector<std::string> referenced;
        for (const auto& f : filesToPack) {
            try {
                Lexer lx(f.second, ".");
                for (const auto& t : lx.tokenize()) {
                    if (t.type != TokenType::STRING) continue;
                    std::string lit;
                    try { lit = std::get<std::string>(t.literal); } catch (...) { continue; }
                    if (DllResolver::looksLikeLibrary(lit) &&
                        std::find(referenced.begin(), referenced.end(), lit) == referenced.end())
                        referenced.push_back(lit);
                }
            } catch (...) { /* a source the lexer rejects will fail at run time anyway */ }
        }

        for (const auto& name : referenced) {
            std::string found = DllResolver::findOnDisk(name, entryDir, dll.searchDirs);
            if (found.empty()) continue; // system library
            if (dll.embedDlls) {
                if (seenLibs.insert(lowerBase(found)).second)
                    dllFiles.push_back({fs::path(found).filename().string(), found});
            } else {
                std::cout << "  -> Dynamic: '" << name << "' found at " << found
                          << "\n     ship it next to the exe, in a dlls/ folder beside it, or set EZ_DLL_PATH\n";
            }
        }

        if (dll.embedDlls) {
            for (const auto& d : dllFiles) {
                std::ifstream in(d.second, std::ios::binary);
                if (!in.is_open()) {
                    std::cerr << "Error: could not read DLL '" << d.second << "'" << std::endl;
                    return false;
                }
                std::stringstream bytes;
                bytes << in.rdbuf();
                filesToPack.push_back({"__dll__/" + d.first, bytes.str()});
                std::cout << "  -> Embedded " << d.first << " (" << bytes.str().length() << " bytes)\n";
            }
            if (dllFiles.empty())
                std::cout << "  -> --static: no native libraries to embed (only system libraries are referenced)\n";
        }

        // Search directories travel with the exe so a dynamic bundle still
        // knows where to look. Relative entries are resolved against the
        // exe's own directory at run time.
        if (!dll.searchDirs.empty()) {
            std::string list;
            for (const auto& d : dll.searchDirs) list += d + "\n";
            filesToPack.push_back({"__dllpath__", list});
        }
    }

    // 3. Build VFS Blob
    std::string vfsBlob;
    uint32_t numFiles = filesToPack.size();
    vfsBlob.append((char*)&numFiles, 4);
    
    for (const auto& f : filesToPack) {
        uint32_t nameLen = f.first.length();
        vfsBlob.append((char*)&nameLen, 4);
        vfsBlob.append(f.first);
        
        uint32_t fileLen = f.second.length();
        vfsBlob.append((char*)&fileLen, 4);
        vfsBlob.append(f.second);
    }
    
    // 4. Copy ez.exe to outputExe
    try {
        std::filesystem::copy_file(exePath, outputExe, std::filesystem::copy_options::overwrite_existing);
    } catch (const std::exception& e) {
        std::cerr << "Error copying executable: " << e.what() << std::endl;
        return false;
    }
    
    // 5. Inject Icon if provided
    if (!iconPath.empty()) {
        if (injectIcon(outputExe, iconPath)) {
            std::cout << "  -> Injected Custom Icon (" << iconPath << ")\n";
        } else {
            std::cout << "  -> Warning: Failed to inject custom icon. Ensure it's a valid .ico file.\n";
        }
    }
    
    // 6. Append VFS Blob
    // Anti-virus may lock the file briefly after EndUpdateResourceA, so we retry a few times
    std::ofstream outFile;
    int retries = 10;
    while (retries > 0) {
        outFile.open(outputExe, std::ios::binary | std::ios::app);
        if (outFile.is_open()) break;
#ifdef _WIN32
        Sleep(100);
#else
        usleep(100000);
#endif
        retries--;
    }
    
    if (!outFile.is_open()) {
        std::cerr << "Error: Could not open output file for appending after 10 retries." << std::endl;
        return false;
    }
    
    outFile.write(vfsBlob.data(), vfsBlob.length());
    uint32_t vfsSize = vfsBlob.length();
    outFile.write((char*)&vfsSize, 4);
    outFile.write("EZPKV1", 6);
    outFile.close();
    
    // 6. Patch PE Header if GUI mode is requested
    if (isGui) {
#ifdef _WIN32
        // 2 = IMAGE_SUBSYSTEM_WINDOWS_GUI
        if (patchPESubsystem(outputExe, 2)) {
            std::cout << "  -> Patched PE Subsystem for GUI Mode (Console Hidden)\n";
        } else {
            std::cout << "  -> Warning: Failed to patch PE Subsystem\n";
        }
#else
        std::cout << "  -> Warning: GUI mode bundling is only supported on Windows.\n";
#endif
    }
    
#ifndef _WIN32
    std::error_code permEc;
    std::filesystem::permissions(outputExe,
        std::filesystem::perms::owner_all | std::filesystem::perms::group_read | std::filesystem::perms::group_exec | std::filesystem::perms::others_read | std::filesystem::perms::others_exec,
        std::filesystem::perm_options::add, permEc);
#endif

    std::cout << "\nSuccess! Created standalone executable: " << outputExe << std::endl;
    return true;
}

