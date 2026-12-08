#include "utils/DllResolver.h"
#include "utils/EzLibPath.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>

namespace fs = std::filesystem;

namespace {

std::mutex                       g_mutex;
std::vector<std::string>         g_cliDirs;
std::string                      g_scriptDir;
std::map<std::string, std::string> g_embedded;   // lower-cased name -> bytes
std::map<std::string, std::string> g_embeddedName; // lower-cased -> original name
std::string                      g_extractDir;   // set once extracted
bool                             g_extractTried = false;

#ifdef _WIN32
constexpr char kListSep = ';';
const char* const kExt = ".dll";
#elif defined(__APPLE__)
constexpr char kListSep = ':';
const char* const kExt = ".dylib";
#else
constexpr char kListSep = ':';
const char* const kExt = ".so";
#endif

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

bool hasDirPart(const std::string& s) {
    return s.find('/') != std::string::npos || s.find('\\') != std::string::npos;
}

std::string baseName(const std::string& s) {
    size_t p = s.find_last_of("/\\");
    return p == std::string::npos ? s : s.substr(p + 1);
}

bool isRegularFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

// Candidate file names for `name`: as written, then with the platform
// extension appended when it has none that looks like a library one.
std::vector<std::string> nameVariants(const std::string& name) {
    std::vector<std::string> v{name};
    if (!DllResolver::looksLikeLibrary(name)) v.push_back(name + kExt);
    return v;
}

std::vector<std::string> envDirs() {
    std::vector<std::string> out;
    const char* e = std::getenv("EZ_DLL_PATH");
    if (!e || !*e) return out;
    std::string s = e, cur;
    for (char c : s) {
        if (c == kListSep) { if (!cur.empty()) out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// 64-bit FNV-1a over every embedded name and byte: the cache directory is
// named after the content, so two bundles never share (or fight over) files
// and a rebuilt bundle with changed DLLs extracts fresh copies.
std::string contentHash() {
    uint64_t h = 1469598103934665603ULL;
    auto mix = [&](const std::string& s) {
        for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
        h ^= 0xFF; h *= 1099511628211ULL;
    };
    for (const auto& kv : g_embedded) { mix(kv.first); mix(kv.second); }
    char buf[17];
    snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)h);
    return buf;
}

// Extract every embedded library into one directory so that a DLL which
// depends on another bundled DLL finds it beside itself. Done lazily: a
// program that never loads a bundled library pays nothing.
// Caller holds g_mutex.
std::string extractLocked() {
    if (g_extractTried) return g_extractDir;
    g_extractTried = true;
    if (g_embedded.empty()) return "";

    std::error_code ec;
    fs::path dir = fs::temp_directory_path(ec);
    if (ec) return "";
    dir /= "ez-dll-" + contentHash();
    fs::create_directories(dir, ec);
    if (ec) return "";

    for (const auto& kv : g_embedded) {
        fs::path out = dir / g_embeddedName[kv.first];
        std::error_code sec;
        if (fs::exists(out, sec) && fs::file_size(out, sec) == kv.second.size())
            continue; // already extracted by an earlier run
        // Write beside, then rename: a concurrent run never sees a half file.
        fs::path tmp = out;
        tmp += ".part" + std::to_string((unsigned long long)(uintptr_t)&kv);
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f.is_open()) return "";
            f.write(kv.second.data(), (std::streamsize)kv.second.size());
            if (!f) return "";
        }
        fs::rename(tmp, out, sec);
        if (sec) { // another run won the race, or the file is loaded and locked
            fs::remove(tmp, sec);
            if (!isRegularFile(out)) return "";
        }
    }
    g_extractDir = dir.string();
    return g_extractDir;
}

// Search `dirs` for any variant of `name`; returns "" if absent.
std::string searchDirs(const std::vector<std::string>& dirs, const std::string& name) {
    for (const auto& d : dirs) {
        if (d.empty()) continue;
        for (const auto& v : nameVariants(name)) {
            fs::path p = fs::path(d) / v;
            if (isRegularFile(p)) {
                std::error_code ec;
                fs::path abs = fs::absolute(p, ec);
                return (ec ? p : abs).string();
            }
        }
    }
    return "";
}

} // namespace

namespace DllResolver {

bool looksLikeLibrary(const std::string& name) {
    std::string l = lower(baseName(name));
    auto ends = [&](const char* e) {
        size_t n = std::char_traits<char>::length(e);
        return l.size() > n && l.compare(l.size() - n, n, e) == 0;
    };
    if (ends(".dll") || ends(".so") || ends(".dylib")) return true;
    // versioned shared objects: libfoo.so.1.2
    return l.find(".so.") != std::string::npos;
}

void addSearchDir(const std::string& dir) {
    if (dir.empty()) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_cliDirs.push_back(dir);
}

const std::vector<std::string>& cliSearchDirs() { return g_cliDirs; }

void setScriptDir(const std::string& dir) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_scriptDir = dir;
}

void addEmbedded(const std::string& name, std::string bytes) {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::string key = lower(baseName(name));
    g_embeddedName[key] = baseName(name);
    g_embedded[key] = std::move(bytes);
    g_extractTried = false; // content changed: hash and extraction are stale
    g_extractDir.clear();
}

bool hasEmbedded() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return !g_embedded.empty();
}

std::string findOnDisk(const std::string& name, const std::string& entryDir,
                       const std::vector<std::string>& extraDirs) {
    std::vector<std::string> dirs = extraDirs;
    for (auto& d : envDirs()) dirs.push_back(d);
    if (!entryDir.empty()) { dirs.push_back(entryDir); dirs.push_back(entryDir + "/dlls"); }
    std::string exeDir = ezExeDir();
    dirs.push_back(exeDir);
    dirs.push_back(exeDir + "dlls");
    if (fs::path(name).is_absolute()) return isRegularFile(name) ? name : "";
    return searchDirs(dirs, name);
}

std::string resolve(const std::string& name) {
    if (name.empty()) return name;

    // An absolute path is the user's explicit choice.
    if (fs::path(name).is_absolute()) {
        for (const auto& v : nameVariants(name))
            if (isRegularFile(v)) return v;
        return name;
    }

    std::lock_guard<std::mutex> lock(g_mutex);

    // 1 + 2: explicit directories.
    std::vector<std::string> dirs = g_cliDirs;
    for (auto& d : envDirs()) dirs.push_back(d);
    std::string hit = searchDirs(dirs, name);
    if (!hit.empty()) return hit;

    // 3: embedded (matched by file name only).
    if (!g_embedded.empty()) {
        std::string base = baseName(name);
        for (const auto& v : nameVariants(base)) {
            if (g_embedded.count(lower(v))) {
                std::string dir = extractLocked();
                if (!dir.empty()) {
                    fs::path p = fs::path(dir) / g_embeddedName[lower(v)];
                    if (isRegularFile(p)) return p.string();
                }
            }
        }
    }

    // 4 + 5: next to the script, then next to the interpreter.
    std::vector<std::string> near;
    if (!g_scriptDir.empty()) { near.push_back(g_scriptDir); near.push_back(g_scriptDir + "/dlls"); }
    std::string exeDir = ezExeDir();
    near.push_back(exeDir);
    near.push_back(exeDir + "dlls");
    hit = searchDirs(near, name);
    if (!hit.empty()) return hit;

    // 6: let the OS loader decide.
    return name;
}

} // namespace DllResolver
