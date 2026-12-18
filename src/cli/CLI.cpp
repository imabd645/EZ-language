#include "cli/CLI.h"
#include "cli/Version.h"
#include "BuiltinDocs.h"
#include "testing/TestRunner.h"
#include "builtins/Builtins.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <unordered_set>
#include <cstdlib>
#include <csignal>
#include <algorithm>
#include <cctype>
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
#include "cli/PackageManager.h"
#include "cli/PermissionScanner.h"
#include "utils/EzLibPath.h"
#include "utils/VersionPragma.h"
#include <map>
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <termios.h>
#include <unistd.h>
#include <sys/wait.h>
#else
#include <termios.h>
#include <unistd.h>
#include <sys/wait.h>
#endif
#include <cstdint>
#include "runtime/SecurityPolicy.h"
#include "utils/DllResolver.h"

namespace fs = std::filesystem;
bool g_disableContracts = false;
bool g_disableTypeCheck = false;
bool g_noWarnings = false;
// Set by --debug. Gates the "Local variables:" dump on an uncaught
// exception's traceback -- off by default because those values can include
// things a script's own output never would (passwords, tokens, request
// bodies), not just because the trace is noisy.
bool g_debugMode = false;

static bool parseSecurityOption(const std::string& arg) {
    if (arg == "--safe" || arg == "-safe") {
        SecurityPolicy::safeMode = true;
        return true;
    }
    if (arg == "--allow-all" || arg == "-A") {
        SecurityPolicy::allowAll = true;
        return true;
    }
    if (arg == "--allow-ffi") {
        SecurityPolicy::safeMode = true;
        SecurityPolicy::allowFFI = true;
        return true;
    }
    if (arg == "--allow-process" || arg == "--allow-run") {
        SecurityPolicy::safeMode = true;
        SecurityPolicy::allowProcess = true;
        return true;
    }
    if (arg == "--allow-net") {
        SecurityPolicy::safeMode = true;
        SecurityPolicy::allowNet = true;
        return true;
    }
    if (arg.rfind("--allow-net=", 0) == 0) {
        SecurityPolicy::safeMode = true;
        SecurityPolicy::allowedNetHosts.push_back(arg.substr(12));
        return true;
    }
    if (arg == "--allow-read") {
        SecurityPolicy::safeMode = true;
        SecurityPolicy::allowRead = true;
        return true;
    }
    if (arg.rfind("--allow-read=", 0) == 0) {
        SecurityPolicy::safeMode = true;
        SecurityPolicy::allowedReadPaths.push_back(arg.substr(13));
        return true;
    }
    if (arg == "--allow-write") {
        SecurityPolicy::safeMode = true;
        SecurityPolicy::allowWrite = true;
        return true;
    }
    if (arg.rfind("--allow-write=", 0) == 0) {
        SecurityPolicy::safeMode = true;
        SecurityPolicy::allowedWritePaths.push_back(arg.substr(14));
        return true;
    }
    if (arg == "--no-prompt") {
        SecurityPolicy::noPrompt = true;
        return true;
    }
    return false;
}


// --dll-path <dir> / --dll-path=<dir>: extra directory searched by
// os_load_lib before the system loader. Repeatable. `i` indexes `arg`; the
// two-argument form consumes the following argv slot too.
static bool parseDllOption(const std::string& arg, int argc, char* argv[], int& i) {
    if (arg == "--dll-path") {
        if (i + 1 >= argc) {
            std::cerr << "Argument expected for --dll-path" << std::endl;
            exit(1);
        }
        DllResolver::addSearchDir(argv[++i]);
        return true;
    }
    if (arg.rfind("--dll-path=", 0) == 0) {
        DllResolver::addSearchDir(arg.substr(11));
        return true;
    }
    return false;
}

static std::string parentDirOf(const std::string& path) {
    size_t p = path.find_last_of("/\\");
    return p == std::string::npos ? std::string(".") : path.substr(0, p);
}

/**
 * Read a line without echoing it, so a password never appears on screen or in
 * a scrollback buffer. Falls back to a normal read if the handle is not a
 * console (a pipe, for instance), because there is nothing to hide there.
 */
static std::string readHiddenLine() {
    std::string line;
#ifdef _WIN32
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    if (in != INVALID_HANDLE_VALUE && GetConsoleMode(in, &mode)) {
        SetConsoleMode(in, mode & ~ENABLE_ECHO_INPUT);
        std::getline(std::cin, line);
        SetConsoleMode(in, mode);
        std::cout << std::endl;
    } else {
        std::getline(std::cin, line);
    }
#else
    struct termios oldt, newt;
    if (tcgetattr(STDIN_FILENO, &oldt) == 0) {
        newt = oldt;
        newt.c_lflag &= ~ECHO;
        tcsetattr(STDIN_FILENO, TCSANOW, &newt);
        std::getline(std::cin, line);
        tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
        std::cout << std::endl;
    } else {
        std::getline(std::cin, line);
    }
#endif
    return line;
}

void signalHandler(int sig) {
    std::cerr << "\n[FATAL] Signal " << sig << " - segfault or abort" << std::endl;
    _exit(139);
}

void terminateHandler() {
    std::cerr << "\n[FATAL] std::terminate() called!" << std::endl;
    if (auto eptr = std::current_exception()) {
        try { std::rethrow_exception(eptr); }
        catch (const std::exception& e) { std::cerr << "  Reason: " << e.what() << std::endl; }
        catch (...) { std::cerr << "  Unknown exception" << std::endl; }
    }
    _exit(140);
}

#ifdef _WIN32
static LONG WINAPI VectoredHandler(PEXCEPTION_POINTERS pExInfo) {
    DWORD code = pExInfo->ExceptionRecord->ExceptionCode;
    if (code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_ILLEGAL_INSTRUCTION) {
        std::cerr << "\n[FATAL] Windows Exception 0x" << std::hex << code << std::dec << std::endl;
        if (code == EXCEPTION_ACCESS_VIOLATION) {
            std::cerr << "  Access violation at address 0x" << std::hex
                      << (uintptr_t)pExInfo->ExceptionRecord->ExceptionInformation[1] << std::dec << std::endl;
        }
        _exit(141);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

// Enforce the script's `#ez-version` version requirement (see utils/VersionPragma.h).
// Runs on the raw text before lexing, so it also works for files whose syntax
// this interpreter cannot parse. Returns the requirement ("" if none).
static std::string enforceVersionOrExit(const std::string& source, const std::string& name) {
    std::string req, err;
    if (!ezver::checkSource(source, name, req, err)) {
        std::cerr << "Error: " << err << std::endl;
        exit(65);
    }
    return req;
}

void runFromSource(const std::string& source, const std::string& path, bool traceExecution = false) {
    enforceVersionOrExit(source, path);

    // Register source for error reporting (line snippets)
    EZ_RegisterSource(path, source);

    Lexer lexer(source, path);
    std::vector<Token> tokens = lexer.tokenize();
    
    if (lexer.hasError()) {
        exit(65);
    }
    
    ASTArena arena;
    Parser parser(tokens, arena);
    std::vector<StmtPtr> statements = parser.parse();
    
    if (parser.hasError()) {
        exit(65);
    }
    
    auto globalEnv = std::make_shared<Environment>();
    auto vm = std::make_shared<BytecodeVM>(globalEnv);
    vm->traceExecution = traceExecution;
    vm->debugMode = g_debugMode;
    
    std::vector<std::string> builtins;
    for (const auto& pair : globalEnv->variables) builtins.push_back(pair.first);
    // Same list the type checker uses, handed to the compiler so it can warn
    // when a bare assignment would overwrite a builtin. The type checker only
    // sees the entry script; imported modules reach the compiler alone.
    BytecodeCompiler::builtinNames.insert(builtins.begin(), builtins.end());
    
    if (!g_disableTypeCheck) {
        TypeChecker typeChecker;
        if (!typeChecker.check(statements, builtins)) {
            exit(65);
        }
    }
    
    BytecodeCompiler compiler(arena);
    compiler.disableContracts = g_disableContracts;
    BytecodeCompiler::suppressWarnings = g_noWarnings;
    
    CompileResult result = compiler.compile(statements);
    if (!result.success) {
        // The compiler formats its own report -- kind, location, source line,
        // detail. Prefixing it with " Error: " here would put a second, less
        // specific label in front of a message that already names its kind.
        std::cerr << "\n" << result.error << std::endl;
        exit(65);
    }

    // Initialize fast global slot array (Issue C: replaces mutex-locked hash lookups)
        vm->initGlobalSlots(result.globalSlotNames);
    
    try {
        vm->execute(result.mainFunction);
        EventLoop::instance().run();
        
        if (g_isTestMode) {
            TestRunner::runAllTests(vm);
        }
    } catch (const RuntimeError& e) {
        // runtimeError() already printed the formatted error + stack trace
        exit(70); 
    } catch (const std::exception& e) {
        std::cerr << "Internal Error: " << e.what() << std::endl;
        exit(70);
    }
}

void runFile(const std::string& path, bool traceExecution) {
    if (path.length() >= 4 && path.substr(path.length() - 4) == ".ezc") {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) {
            std::cerr << "Error: Could not open binary file '" << path << "'" << std::endl;
            exit(65);
        }
        
        std::vector<std::string> globalSlots;
        std::shared_ptr<BytecodeFunction> mainFunc;
        try {
            mainFunc = BytecodeSerializer::deserialize(file, globalSlots);
        } catch (const ezver::VersionError& e) {
            std::cerr << "Error: " << path << ": " << e.what() << std::endl;
            exit(65);
        } catch (const std::exception& e) {
            std::cerr << "Error decoding .ezc file: " << e.what() << std::endl;
            exit(65);
        }
        
        auto globalEnv = std::make_shared<Environment>();
        auto vm = std::make_shared<BytecodeVM>(globalEnv);
        vm->traceExecution = traceExecution;
        vm->debugMode = g_debugMode;
        vm->initGlobalSlots(globalSlots);
        
        try {
            vm->execute(mainFunc);
            EventLoop::instance().run();
            
            if (g_isTestMode) {
                TestRunner::runAllTests(vm);
            }
        } catch (const RuntimeError& e) {
            exit(70); 
        } catch (const std::exception& e) {
            std::cerr << "Internal Error: " << e.what() << std::endl;
            exit(70);
        }
        return;
    }

    std::ifstream file(path);
    if (!file.is_open()) {
        std::cerr << "Error: Could not open file '" << path << "'" << std::endl;
        exit(65);
    }
    
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string source = buffer.str();
    
    if (source.size() >= 3 && (unsigned char)source[0] == 0xEF && (unsigned char)source[1] == 0xBB && (unsigned char)source[2] == 0xBF) {
        source = source.substr(3); // Skip UTF-8 BOM
    } else if (source.size() >= 2 && (unsigned char)source[0] == 0xFF && (unsigned char)source[1] == 0xFE) {
        std::cerr << "Error: File '" << path << "' is encoded in UTF-16LE. EZ currently only supports UTF-8. Please save the file as UTF-8 (Without BOM) in your editor." << std::endl;
        exit(65);
    } else if (source.size() >= 2 && (unsigned char)source[0] == 0xFE && (unsigned char)source[1] == 0xFF) {
        std::cerr << "Error: File '" << path << "' is encoded in UTF-16BE. EZ currently only supports UTF-8. Please save the file as UTF-8 (Without BOM) in your editor." << std::endl;
        exit(65);
    }
    
    runFromSource(source, path, traceExecution);
}

#ifdef _WIN32
static volatile bool g_watchInterrupted = false;
static BOOL WINAPI watchCtrlHandler(DWORD fdwCtrlType) {
    if (fdwCtrlType == CTRL_C_EVENT || fdwCtrlType == CTRL_BREAK_EVENT) {
        g_watchInterrupted = true;
        return 1;
    }
    return 0;
}
#else
static volatile sig_atomic_t g_watchInterrupted = 0;
static void watchSigHandler(int) {
    g_watchInterrupted = 1;
}
#endif

static std::map<std::string, fs::file_time_type> getWatchSnapshot(const std::string& scriptPath) {
    std::map<std::string, fs::file_time_type> snapshot;
    std::error_code ec;

    if (fs::exists(scriptPath, ec)) {
        snapshot[fs::absolute(scriptPath, ec).string()] = fs::last_write_time(scriptPath, ec);
    }

    std::string scriptDir = ".";
    size_t lastSlash = scriptPath.find_last_of("\\/");
    if (lastSlash != std::string::npos) {
        scriptDir = scriptPath.substr(0, lastSlash);
    }

    std::vector<std::string> dirs = { scriptDir };
    if (scriptDir != "." && scriptDir != "./") dirs.push_back(".");

    for (const auto& d : dirs) {
        if (!fs::exists(d, ec) || !fs::is_directory(d, ec)) continue;
        for (auto it = fs::recursive_directory_iterator(d, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) { ec.clear(); break; }
            if (it->is_regular_file(ec)) {
                std::string pathStr = it->path().string();
                if ((pathStr.size() >= 3 && pathStr.substr(pathStr.size() - 3) == ".ez") ||
                    pathStr.find("package.ez") != std::string::npos) {
                    snapshot[fs::absolute(it->path(), ec).string()] = fs::last_write_time(it->path(), ec);
                }
            }
        }
    }
    return snapshot;
}

static bool checkWatchModified(const std::map<std::string, fs::file_time_type>& prev,
                               std::map<std::string, fs::file_time_type>& current,
                               const std::string& scriptPath,
                               std::string& changedFile) {
    current = getWatchSnapshot(scriptPath);
    for (const auto& [path, time] : current) {
        auto it = prev.find(path);
        if (it == prev.end()) {
            changedFile = path;
            return true;
        }
        if (it->second != time) {
            changedFile = path;
            return true;
        }
    }
    for (const auto& [path, time] : prev) {
        if (current.find(path) == current.end()) {
            changedFile = path;
            return true;
        }
    }
    return false;
}

void runWatch(const std::string& scriptPath, const std::vector<std::string>& extraArgs) {
    std::cout << "[ez watch] Starting watcher for '" << scriptPath << "'..." << std::endl;

    std::string exePath;
#ifdef _WIN32
    char buf[4096];
    if (GetModuleFileNameA(NULL, buf, sizeof(buf))) {
        exePath = buf;
    } else {
        exePath = ezExeDir() + "ez.exe";
    }
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) == 0) {
        exePath = buf;
    } else {
        exePath = ezExeDir() + "ez";
    }
#else
    char buf[4096];
    ssize_t count = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (count > 0) {
        buf[count] = '\0';
        exePath = buf;
    } else {
        exePath = ezExeDir() + "ez";
    }
#endif

#ifdef _WIN32
    SetConsoleCtrlHandler(watchCtrlHandler, 1);
#else
    signal(SIGINT, watchSigHandler);
    signal(SIGTERM, watchSigHandler);
#endif

    std::map<std::string, fs::file_time_type> snapshot = getWatchSnapshot(scriptPath);

    while (!g_watchInterrupted) {
        std::cout << "\n[ez watch] Running " << scriptPath << "..." << std::endl;

#ifdef _WIN32
        std::string cmdLine = "\"" + exePath + "\" \"" + scriptPath + "\"";
        for (const auto& arg : extraArgs) {
            cmdLine += " \"" + arg + "\"";
        }

        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        ZeroMemory(&pi, sizeof(pi));

        std::vector<char> cmdBuf(cmdLine.begin(), cmdLine.end());
        cmdBuf.push_back('\0');

        BOOL created = CreateProcessA(
            NULL,
            cmdBuf.data(),
            NULL,
            NULL,
            1,
            0,
            NULL,
            NULL,
            &si,
            &pi
        );

        if (!created) {
            std::cerr << "[ez watch] Failed to start process (Error " << GetLastError() << ")" << std::endl;
            return;
        }

        bool childRunning = true;
        std::string changedFile;

        while (!g_watchInterrupted) {
            DWORD waitRes = WaitForSingleObject(pi.hProcess, 200);
            if (waitRes == WAIT_OBJECT_0) {
                DWORD exitCode = 0;
                GetExitCodeProcess(pi.hProcess, &exitCode);
                childRunning = false;
                std::cout << "[ez watch] Process exited with code " << exitCode << ". Waiting for changes..." << std::endl;
                break;
            }

            std::map<std::string, fs::file_time_type> current;
            if (checkWatchModified(snapshot, current, scriptPath, changedFile)) {
                snapshot = current;
                std::cout << "\n[ez watch] File change detected: " << fs::path(changedFile).filename().string() << ". Restarting..." << std::endl;
                TerminateProcess(pi.hProcess, 0);
                WaitForSingleObject(pi.hProcess, 1000);
                childRunning = false;
                break;
            }
        }

        if (childRunning) {
            TerminateProcess(pi.hProcess, 0);
        }
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);

        while (!g_watchInterrupted && !childRunning) {
            Sleep(200);
            std::map<std::string, fs::file_time_type> current;
            if (checkWatchModified(snapshot, current, scriptPath, changedFile)) {
                snapshot = current;
                std::cout << "\n[ez watch] File change detected: " << fs::path(changedFile).filename().string() << ". Restarting..." << std::endl;
                break;
            }
        }
#else
        pid_t pid = fork();
        if (pid == 0) {
            std::vector<char*> args;
            args.push_back(const_cast<char*>(exePath.c_str()));
            args.push_back(const_cast<char*>(scriptPath.c_str()));
            for (const auto& a : extraArgs) {
                args.push_back(const_cast<char*>(a.c_str()));
            }
            args.push_back(nullptr);
            execv(exePath.c_str(), args.data());
            _exit(127);
        } else if (pid > 0) {
            bool childRunning = true;
            std::string changedFile;

            while (!g_watchInterrupted) {
                int status = 0;
                pid_t res = waitpid(pid, &status, WNOHANG);
                if (res > 0) {
                    childRunning = false;
                    int exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
                    std::cout << "[ez watch] Process exited with code " << exitCode << ". Waiting for changes..." << std::endl;
                    break;
                }

                usleep(200000);
                std::map<std::string, fs::file_time_type> current;
                if (checkWatchModified(snapshot, current, scriptPath, changedFile)) {
                    snapshot = current;
                    std::cout << "\n[ez watch] File change detected: " << fs::path(changedFile).filename().string() << ". Restarting..." << std::endl;
                    kill(pid, SIGTERM);
                    waitpid(pid, &status, 0);
                    childRunning = false;
                    break;
                }
            }

            if (childRunning) {
                kill(pid, SIGKILL);
                int status = 0;
                waitpid(pid, &status, 0);
            }

            while (!g_watchInterrupted && !childRunning) {
                usleep(200000);
                std::map<std::string, fs::file_time_type> current;
                if (checkWatchModified(snapshot, current, scriptPath, changedFile)) {
                    snapshot = current;
                    std::cout << "\n[ez watch] File change detected: " << fs::path(changedFile).filename().string() << ". Restarting..." << std::endl;
                    break;
                }
            }
        }
#endif
    }
    std::cout << "\n[ez watch] Stopped." << std::endl;
}

void compileFileToEzc(const std::string& path) {
    std::ifstream file(path);
    if (!file.is_open()) {
        std::cerr << "Error: Could not open file '" << path << "'" << std::endl;
        exit(65);
    }
    
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string source = buffer.str();
    
    if (source.size() >= 3 && (unsigned char)source[0] == 0xEF && (unsigned char)source[1] == 0xBB && (unsigned char)source[2] == 0xBF) {
        source = source.substr(3);
    } else if (source.size() >= 2 && (unsigned char)source[0] == 0xFF && (unsigned char)source[1] == 0xFE) {
        std::cerr << "Error: File '" << path << "' is encoded in UTF-16LE. EZ currently only supports UTF-8. Please save the file as UTF-8 (Without BOM) in your editor." << std::endl;
        exit(65);
    } else if (source.size() >= 2 && (unsigned char)source[0] == 0xFE && (unsigned char)source[1] == 0xFF) {
        std::cerr << "Error: File '" << path << "' is encoded in UTF-16BE. EZ currently only supports UTF-8. Please save the file as UTF-8 (Without BOM) in your editor." << std::endl;
        exit(65);
    }
    
    std::string entryRequirement = enforceVersionOrExit(source, path);
    BytecodeCompiler::moduleRequirements.clear();

    EZ_RegisterSource(path, source);
    Lexer lexer(source, path);
    std::vector<Token> tokens = lexer.tokenize();
    if (lexer.hasError()) exit(65);
    
    ASTArena arena;
    Parser parser(tokens, arena);
    std::vector<StmtPtr> statements = parser.parse();
    if (parser.hasError()) exit(65);
    
    auto globalEnv = std::make_shared<Environment>();
    BytecodeVM vm(globalEnv); // This registers all built-in functions
    
    std::vector<std::string> builtins;
    for (const auto& pair : globalEnv->variables) builtins.push_back(pair.first);
    // Same list the type checker uses, handed to the compiler so it can warn
    // when a bare assignment would overwrite a builtin. The type checker only
    // sees the entry script; imported modules reach the compiler alone.
    BytecodeCompiler::builtinNames.insert(builtins.begin(), builtins.end());
    
    TypeChecker typeChecker;
    if (!typeChecker.check(statements, builtins)) exit(65);
    
    BytecodeCompiler compiler(arena);
    compiler.disableContracts = g_disableContracts;
    CompileResult result = compiler.compile(statements);
    if (!result.success) {
        // The compiler formats its own report -- kind, location, source line,
        // detail. Prefixing it with " Error: " here would put a second, less
        // specific label in front of a message that already names its kind.
        std::cerr << "\n" << result.error << std::endl;
        exit(65);
    }
    
    std::string outPath = path;
    size_t dot = outPath.find_last_of(".");
    if (dot != std::string::npos) outPath = outPath.substr(0, dot);
    outPath += ".ezc";
    
    std::ofstream outFile(outPath, std::ios::binary);
    if (!outFile.is_open()) {
        std::cerr << "Error: Could not open output file '" << outPath << "'" << std::endl;
        exit(65);
    }
    // The .ezc carries the entry script's requirement plus those of every
    // module compiled into it, so none of them can be bypassed by shipping
    // the bytecode instead of the source.
    std::vector<std::string> allRequirements{entryRequirement};
    allRequirements.insert(allRequirements.end(),
                           BytecodeCompiler::moduleRequirements.begin(),
                           BytecodeCompiler::moduleRequirements.end());
    std::string storedRequirement = ezver::mergeRequirements(allRequirements);
    if (storedRequirement.empty() && !entryRequirement.empty()) {
        std::cerr << "Warning: combined version requirements are too long to store; "
                     "keeping only '" << entryRequirement << "'." << std::endl;
        storedRequirement = entryRequirement;
    }
    BytecodeSerializer::serialize(result.mainFunction, result.globalSlotNames, outFile, storedRequirement);
    std::cout << "Compiled successfully to " << outPath;
    if (!storedRequirement.empty()) std::cout << " (requires EZ " << storedRequirement << ")";
    std::cout << std::endl;
}

void dumpFileToEzasm(const std::string& path) {
    std::ifstream file(path);
    if (!file.is_open()) {
        std::cerr << "Error: Could not open file '" << path << "'" << std::endl;
        exit(65);
    }
    
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string source = buffer.str();
    
    enforceVersionOrExit(source, path);

    EZ_RegisterSource(path, source);
    Lexer lexer(source, path);
    std::vector<Token> tokens = lexer.tokenize();
    if (lexer.hasError()) exit(65);
    
    ASTArena arena;
    Parser parser(tokens, arena);
    std::vector<StmtPtr> statements = parser.parse();
    if (parser.hasError()) exit(65);
    
    auto globalEnv = std::make_shared<Environment>();
    auto vm = std::make_shared<BytecodeVM>(globalEnv);
    
    std::vector<std::string> builtins;
    for (const auto& pair : globalEnv->variables) builtins.push_back(pair.first);
    // Same list the type checker uses, handed to the compiler so it can warn
    // when a bare assignment would overwrite a builtin. The type checker only
    // sees the entry script; imported modules reach the compiler alone.
    BytecodeCompiler::builtinNames.insert(builtins.begin(), builtins.end());
    
    TypeChecker typeChecker;
    if (!typeChecker.check(statements, builtins)) exit(65);
    
    BytecodeCompiler compiler(arena);
    compiler.disableContracts = g_disableContracts;
    CompileResult result = compiler.compile(statements);
    if (!result.success) {
        // The compiler formats its own report -- kind, location, source line,
        // detail. Prefixing it with " Error: " here would put a second, less
        // specific label in front of a message that already names its kind.
        std::cerr << "\n" << result.error << std::endl;
        exit(65);
    }
    
    std::string outPath = path; 
    size_t dot = outPath.find_last_of(".");
    if (dot != std::string::npos) outPath = outPath.substr(0, dot);
    outPath += ".ezb";
    
    std::ofstream outFile(outPath);
    if (!outFile.is_open()) {
        std::cerr << "Error: Could not open output file '" << outPath << "'" << std::endl;
        exit(65);
    }
    
    auto old_buf = std::cout.rdbuf(outFile.rdbuf());
    
    std::function<void(const std::shared_ptr<BytecodeFunction>&)> dis;
    dis = [&](const std::shared_ptr<BytecodeFunction>& f) {
        f->chunk.disassemble(f->name.empty() ? "main" : f->name, &result.globalSlotNames, &f->nestedFunctions);
        for (const auto& nf : f->nestedFunctions) {
            std::cout << "\n";
            dis(nf);
        }
    };
    
    dis(result.mainFunction);
    
    std::cout.rdbuf(old_buf);
    std::cout << "Disassembled successfully to " << outPath << " (Open this in VS Code to review)" << std::endl;
}

bool patchPESubsystem(const std::string& exePath, uint16_t newSubsystem) {
    std::fstream file(exePath, std::ios::in | std::ios::out | std::ios::binary);
    if (!file.is_open()) return false;
    
    // Read DOS header e_lfanew
    int32_t e_lfanew = 0;
    file.seekg(0x3C);
    file.read((char*)&e_lfanew, 4);
    
    // Check PE signature
    file.seekg(e_lfanew);
    char signature[4];
    file.read(signature, 4);
    if (signature[0] != 'P' || signature[1] != 'E') return false; // Not a valid PE file
    
    // The Subsystem field is at offset 68 into the Optional Header
    // e_lfanew + 4 (Signature) + 20 (COFF Header) + 68 = e_lfanew + 92
    file.seekg(e_lfanew + 92);
    file.write((char*)&newSubsystem, 2);
    return true;
}

#include <set>

void showVersion() {
    std::cout << "EZ " << EZ_VERSION_STRING << std::endl;
}

void showHelp() {
    std::cout << "EZ " << EZ_VERSION_STRING << "\n"
R"(
Usage:
  ez [options] [file.ez] [args...]
  ez <command> [arguments]
  ez help [command]

Run:
  ez                          Start the interactive REPL
  ez <file.ez> [args...]      Run a script; args are available as argv
  ez -c, -e, --eval <code>    Run a code string
  ez -w, --watch <file.ez>    Run a script and re-run it when it changes
  ez test, --test <file.ez>   Run a script in test mode
  ez <file.ez> -- [args...]   Pass everything after -- to the script untouched
  ez <file.ez> --compile      Compile to .ezc bytecode
  ez <file.ez> --dump         Write a bytecode disassembly

Build:
  ez bundle <file.ez> [out.exe] [options]
      --gui                   Hide the console window (Windows)
      --icon <file.ico>       Set the executable icon (Windows)
      --static                Embed the native libraries the program loads
      --dynamic               Locate native libraries at run time (default)
      --dll <file>            Embed an additional library (implies --static)
      --dll-path <dir>        Search <dir> for libraries (repeatable)
  ez permissions <file.ez>    List the capabilities a script requires

Documentation:
  ez doc <builtin>            Show embedded documentation for a builtin
  ez doc <file.ez>:<task>     Show docs attached to a task with /// comments
  ez doc --list               List documented builtins and API entries
  ez doctor                   Check interpreter and standard-library setup
  ez explain <error>          Explain a known compiler or runtime error
  ez explain --list           List supported error explanations

Packages:
  ez install [pkg[@range]...] Install packages, or all from package.ez
  ez uninstall <pkg>          Remove a package
  ez list                     List installed packages
  ez search <query>           Search the registry
  ez info <pkg>               Show package details
  ez init <name>              Create a new package
  ez install --help           Show package command options

Registry:
  ez register | login | logout | whoami
  ez publish                  Publish the package in the current directory
  ez yank | unyank <pkg>@<version>
  ez config registry [url]    Show or set the registry URL

Options:
  --dll-path <dir>            Add a directory searched by os_load_lib
                              (repeatable; EZ_DLL_PATH is also honoured)
  --trace                     Trace bytecode execution
  --debug                     Include local variables in error tracebacks
  --no-typecheck              Disable the static type checker
  --no-contracts              Disable contract enforcement
  --ignore-version            Ignore the `#ez-version` version requirement of scripts and .ezc files
  -W, --no-warnings           Suppress compiler warnings
  -v, --version               Print the version
  -h, --help                  Show this help
  --                          Stop parsing options; pass remaining args to script

Sandbox:
  --safe                      Deny file, network, process and FFI access by default
  --allow-read[=path]         Permit file reads
  --allow-write[=path]        Permit file writes
  --allow-net[=host]          Permit network access
  --allow-process             Permit process execution
  --allow-ffi                 Permit native library access
  -A, --allow-all             Permit everything
  --no-prompt                 Fail instead of asking for permission
)";
}

static void showCommandHelp(const std::string& command) {
    if (command == "doc") {
        std::cout << "Usage: ez doc <builtin> | ez doc <file.ez>:<task> | ez doc --list\n"
                     "Show embedded builtin docs or /// comments attached to a task.\n";
    } else if (command == "builtins" || command == "builtin") {
        std::cout << "Usage: ez help builtins\n"
                     "List builtin documentation entries. Use 'ez doc <name>' to read one.\n";
        showBuiltinDocList();
    } else if (command == "help") {
        std::cout << "Usage: ez help [command]\n"
                     "Show general help or usage for a command. Use 'ez help doc' for API docs.\n";
    } else if (command == "version" || command == "--version" || command == "-v") {
        std::cout << "Usage: ez --version\nPrint the interpreter version.\n";
    } else if (command == "install" || command == "i" || command == "add") {
        std::cout << "Usage: ez install [--local] [--force] [pkg[@range]...]\n"
                     "Install package(s), or packages declared in package.ez.\n"
                     "Options:\n"
                     "  --local, -L    Install into ./lib instead of the global <ez>/lib\n"
                     "                 (local packages override global ones for this app)\n"
                     "  --force, -f    Replace an existing installation\n";
    } else if (command == "bundle") {
        std::cout << "Usage: ez bundle <entry.ez> [output.exe] [options]\n"
                     "Options: --gui, --icon <file.ico>, --static, --dynamic,\n"
                     "         --dll <file>, --dll-path <dir>\n";
    } else if (command == "permissions" || command == "perm") {
        std::cout << "Usage: ez permissions <script.ez>\n"
                     "List filesystem, network, process, and FFI capabilities used by a script.\n";
    } else if (command == "uninstall" || command == "remove" || command == "rm") {
        std::cout << "Usage: ez uninstall [--local] <package>\n"
                     "Remove an installed package (use --local for ./lib).\n";
    } else if (command == "search") {
        std::cout << "Usage: ez search <query>\n"
                     "Search the package registry.\n";
    } else if (command == "info" || command == "show") {
        std::cout << "Usage: ez info <package>\n"
                     "Show package details.\n";
    } else if (command == "test" || command == "--test") {
        std::cout << "Usage: ez test <script.ez> [options] [args...]\n"
                     "Run a script in test mode. Options include --trace, --debug,\n"
                     "--watch, --no-typecheck, and --no-contracts.\n";
    } else if (command == "init") {
        std::cout << "Usage: ez init <name>\n"
                     "Create a package skeleton in the current directory.\n";
    } else if (command == "watch" || command == "--watch" || command == "-w") {
        std::cout << "Usage: ez watch <script.ez> [args...]\n"
                     "Run a script and restart it when the source file changes.\n";
    } else if (command == "-c" || command == "--eval" || command == "-e") {
        std::cout << "Usage: ez -c <code> [args...]\n"
                     "Run source code directly from the command line.\n";
    } else if (command == "list" || command == "ls") {
        std::cout << "Usage: ez list\nList installed packages.\n";
    } else if (command == "publish") {
        std::cout << "Usage: ez publish\nPublish the package in the current directory.\n";
    } else if (command == "yank" || command == "unyank") {
        std::cout << "Usage: ez " << command << " <package>@<version>\n"
                     "Mark a published package version as yanked or restore it.\n";
    } else if (command == "login") {
        std::cout << "Usage: ez login\nAuthenticate with the package registry.\n";
    } else if (command == "register" || command == "signup") {
        std::cout << "Usage: ez register\nCreate a package-registry account.\n";
    } else if (command == "logout") {
        std::cout << "Usage: ez logout\nRemove saved package-registry credentials.\n";
    } else if (command == "whoami") {
        std::cout << "Usage: ez whoami\nShow the authenticated registry user.\n";
    } else if (command == "config") {
        std::cout << "Usage: ez config registry [url]\nShow or set the package registry URL.\n";
    } else if (command == "doctor") {
        std::cout << "Usage: ez doctor\n"
                     "Check executable, embedded docs, and adjacent lib/ directory.\n";
    } else if (command == "explain") {
        std::cout << "Usage: ez explain <error message> | ez explain --list\n"
                     "Show a plain-language explanation for a recognized error.\n";
    } else {
        std::string error;
        if (showDocTarget(command, error)) return;
        showHelp();
    }
}

struct BuiltinDocSection {
    std::string name;
    std::string text;
};

static std::string trimDocHeading(std::string value) {
    const auto notSpace = [](unsigned char ch) { return !std::isspace(ch); };
    auto first = std::find_if(value.begin(), value.end(), notSpace);
    auto last = std::find_if(value.rbegin(), value.rend(), notSpace).base();
    if (first >= last) return {};
    return std::string(first, last);
}

static const std::vector<BuiltinDocSection>& builtinDocSections() {
    static const std::vector<BuiltinDocSection> sections = [] {
        std::vector<BuiltinDocSection> result;
        std::istringstream input(EZ_BUILTINS_DOC);
        std::string line;
        std::string currentName;
        std::ostringstream currentText;
        auto finishSection = [&] {
            if (!currentName.empty()) {
                result.push_back({currentName, currentText.str()});
                currentName.clear();
                currentText.str(std::string());
                currentText.clear();
            }
        };

        while (std::getline(input, line)) {
            if (line.rfind("### ", 0) == 0) {
                finishSection();
                currentName = trimDocHeading(line.substr(4));
                currentText << line << '\n';
            } else if (line.rfind("## ", 0) == 0) {
                finishSection();
            } else if (!currentName.empty()) {
                currentText << line << '\n';
            }
        }
        finishSection();
        return result;
    }();
    return sections;
}

void showBuiltinDocList() {
    const auto& sections = builtinDocSections();
    std::cout << "Documented builtin/API entries (" << sections.size() << "):\n";
    for (const auto& section : sections) {
        std::cout << "  " << section.name << '\n';
    }
}

static std::string lowercaseAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

static std::string normalizeBuiltinDocName(std::string name) {
    name = lowercaseAscii(trimDocHeading(std::move(name)));
    if (name.size() >= 8 && name.compare(name.size() - 8, 8, " (class)") == 0) {
        name.erase(name.size() - 8);
    } else if (name.size() >= 6 && name.compare(name.size() - 6, 6, " class") == 0) {
        name.erase(name.size() - 6);
    }
    return trimDocHeading(std::move(name));
}

static bool sectionHasBuiltinName(const std::string& sectionName, const std::string& name,
                                 bool exactOnly = false) {
    const std::string normalizedName = normalizeBuiltinDocName(name);
    size_t start = 0;
    while (start <= sectionName.size()) {
        const size_t separator = sectionName.find('/', start);
        const size_t end = separator == std::string::npos ? sectionName.size() : separator;
        const std::string candidate = trimDocHeading(sectionName.substr(start, end - start));
        if (candidate == name ||
            (!exactOnly && normalizeBuiltinDocName(candidate) == normalizedName)) {
            return true;
        }
        if (separator == std::string::npos) break;
        start = separator + 1;
    }
    return false;
}

static std::string stripMarkdownInline(std::string line) {
    std::string rendered;
    rendered.reserve(line.size());
    for (size_t i = 0; i < line.size();) {
        if (line.compare(i, 2, "**") == 0) {
            i += 2;
        } else if (line[i] == '`') {
            ++i;
        } else {
            rendered += line[i++];
        }
    }
    return rendered;
}

static void printBuiltinDoc(const std::string& markdown) {
    std::istringstream input(markdown);
    std::string line;
    bool inCodeBlock = false;
    bool previousLineBlank = true;
    std::vector<std::string> tableHeaders;
    auto printBlankLine = [&]() {
        if (!previousLineBlank) std::cout << '\n';
        previousLineBlank = true;
    };

    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("```", 0) == 0) {
            inCodeBlock = !inCodeBlock;
            if (!inCodeBlock) printBlankLine();
            continue;
        }
        if (inCodeBlock) {
            if (line.empty()) {
                printBlankLine();
            } else {
                std::cout << "  " << line << '\n';
                previousLineBlank = false;
            }
            continue;
        }
        if (line.rfind("### ", 0) == 0) {
            printBlankLine();
            const std::string heading = stripMarkdownInline(line.substr(4));
            std::cout << heading << '\n' << std::string(heading.size(), '=') << "\n\n";
            previousLineBlank = true;
            continue;
        }
        if (line == "---") {
            printBlankLine();
            continue;
        }
        if (!line.empty() && line.front() == '|') {
            std::vector<std::string> cells;
            std::string cell;
            for (size_t i = 1; i < line.size(); ++i) {
                if (line[i] == '\\' && i + 1 < line.size() && line[i + 1] == '|') {
                    cell += '|';
                    ++i;
                } else if (line[i] == '|') {
                    cells.push_back(trimDocHeading(std::move(cell)));
                    cell.clear();
                } else {
                    cell += line[i];
                }
            }
            if (!cell.empty()) cells.push_back(trimDocHeading(std::move(cell)));
            if (cells.empty()) continue;
            if (std::all_of(line.begin(), line.end(), [](char ch) {
                    return ch == '|' || ch == '-' || ch == ':' ||
                           std::isspace(static_cast<unsigned char>(ch));
                })) {
                continue;
            }
            if (cells[0] == "Method" || cells[0] == "Static") {
                tableHeaders = std::move(cells);
                continue;
            }

            std::cout << "  ";
            bool firstCell = true;
            for (size_t i = 0; i < cells.size(); ++i) {
                if (cells[i].empty()) continue;
                if (!firstCell) std::cout << "; ";
                const std::string label = i < tableHeaders.size() ? tableHeaders[i] : "Value";
                std::cout << label << ": " << stripMarkdownInline(cells[i]);
                firstCell = false;
            }
            std::cout << '\n';
            previousLineBlank = false;
            continue;
        }

        line = stripMarkdownInline(std::move(line));
        if (trimDocHeading(line).empty()) {
            printBlankLine();
        } else {
            std::cout << line << '\n';
            previousLineBlank = false;
        }
    }
}

bool showBuiltinDoc(const std::string& name) {
    for (const auto& section : builtinDocSections()) {
        if (sectionHasBuiltinName(section.name, name, true)) {
            printBuiltinDoc(section.text);
            return true;
        }
    }
    for (const auto& section : builtinDocSections()) {
        if (sectionHasBuiltinName(section.name, name)) {
            printBuiltinDoc(section.text);
            return true;
        }
    }
    return false;
}

static bool splitSourceDocTarget(const std::string& target, std::string& path, std::string& taskName) {
    const std::string lowered = lowercaseAscii(target);
    const size_t marker = lowered.rfind(".ez:");
    if (marker == std::string::npos) return false;
    path = target.substr(0, marker + 3);
    taskName = target.substr(marker + 4);
    return true;
}

static std::string taskNameFromDeclaration(const std::string& sourceLine) {
    const std::string line = trimDocHeading(sourceLine);
    const size_t taskPos = line.find("task");
    if (taskPos == std::string::npos ||
        (taskPos > 0 && (std::isalnum(static_cast<unsigned char>(line[taskPos - 1])) ||
                         line[taskPos - 1] == '_')) ||
        taskPos + 4 >= line.size() ||
        !std::isspace(static_cast<unsigned char>(line[taskPos + 4]))) {
        return {};
    }

    std::istringstream prefix(line.substr(0, taskPos));
    std::string modifier;
    while (prefix >> modifier) {
        if (modifier != "static" && modifier != "shown" &&
            modifier != "hidden" && modifier != "async" &&
            modifier != "export") {
            return {};
        }
    }

    size_t nameStart = taskPos + 4;
    while (nameStart < line.size() &&
           std::isspace(static_cast<unsigned char>(line[nameStart]))) {
        ++nameStart;
    }
    if (nameStart >= line.size() ||
        !(std::isalpha(static_cast<unsigned char>(line[nameStart])) ||
          line[nameStart] == '_')) {
        return {};
    }
    size_t nameEnd = nameStart + 1;
    while (nameEnd < line.size() &&
           (std::isalnum(static_cast<unsigned char>(line[nameEnd])) ||
            line[nameEnd] == '_')) {
        ++nameEnd;
    }
    return line.substr(nameStart, nameEnd - nameStart);
}

static bool showSourceDoc(const std::string& path, const std::string& taskName,
                          std::string& error) {
    if (taskName.empty()) {
        error = "Expected a task name after '.ez:' (example: ez doc app.ez:greet).";
        return false;
    }

    std::ifstream source(path);
    if (!source) {
        error = "Could not read source file '" + path + "'.";
        return false;
    }

    std::vector<std::string> commentLines;
    std::string line;
    int lineNumber = 0;
    int commentStartLine = 0;
    while (std::getline(source, line)) {
        ++lineNumber;
        const std::string trimmed = trimDocHeading(line);
        if (trimmed.rfind("///", 0) == 0) {
            if (commentLines.empty()) commentStartLine = lineNumber;
            commentLines.push_back(trimDocHeading(trimmed.substr(3)));
            continue;
        }
        if (commentLines.empty()) continue;
        if (trimmed.empty() || trimmed[0] == '@') continue;

        const std::string declaredName = taskNameFromDeclaration(line);
        if (declaredName == taskName) {
            std::cout << "Documentation for task `" << taskName << "`\n\n";
            for (const auto& comment : commentLines) std::cout << comment << '\n';
            std::cout << "\nDeclaration: `" << trimmed << "`\n"
                      << "Source: " << path << ":" << lineNumber
                      << " (docs begin at line " << commentStartLine << ")\n";
            return true;
        }
        commentLines.clear();
    }

    error = "No `///` documentation was found immediately before task '" +
            taskName + "' in '" + path + "'.";
    return false;
}

bool showDocTarget(const std::string& target, std::string& error) {
    std::string path;
    std::string taskName;
    if (splitSourceDocTarget(target, path, taskName)) {
        return showSourceDoc(path, taskName, error);
    }
    if (showBuiltinDoc(target)) return true;
    error = "No builtin documentation found for '" + target +
            "'. Run 'ez doc --list' to see documented entries.";
    return false;
}

struct ErrorExplanation {
    std::vector<std::string> matches;
    std::string title;
    std::string detail;
    std::string fix;
    std::string example;
};

static const std::vector<ErrorExplanation>& errorExplanations() {
    static const std::vector<ErrorExplanation> explanations = {
        {{"ffi memory access violation", "ffi out-of-bounds access"},
         "FFI memory access",
         "A native pointer was invalid, the memory was no longer live, or the access crossed a tracked allocation boundary.",
         "Check the native function signature, pointer lifetime, allocation size, and byte offset. FFI calls are unsafe; only pass trusted pointers.",
         "ptr = os_alloc(16)\nos_write_uint32(ptr, 0, 42)\nos_free(ptr)"},
        {{"safe mode", "permission denied", "permission required"},
         "Permission denied",
         "An operation was denied by the current environment. In EZ this may be due to safe mode; the operating system can also deny file or network access.",
         "Check the safe-mode capabilities and the operating-system permissions for the requested resource.",
         "ez --safe --allow-read=./data app.ez"},
        {{"cannot index nil", "indexing nil", "cannot index a nil"},
         "Indexing nil",
         "The value before `[...]` is nil, so it has no elements or keys to read.",
         "Check where the value is assigned and handle the nil case before indexing it.",
         "when user != nil {\n  out user[\"name\"]\n}"},
        {{"is nil, so it cannot be called", "cannot call nil", "cannot call a nil"},
         "Calling nil",
         "The expression being called currently evaluates to nil. Common causes are a misspelled name, a missing import, or a function that was never assigned.",
         "Check the function name and imports, and confirm the value is callable before invoking it.",
         "when handler != nil {\n  handler()\n}"},
        {{"undefined variable", "used before it is defined", "not declared"},
         "Undefined or out-of-scope name",
         "The name is unavailable at this point in the program, often because of a typo, declaration order, or scope boundary.",
         "Check spelling and scope, and define or import the value before using it.",
         "task greet() {\n  name = \"EZ\"\n  give \"Hello \" + name\n}"},
        {{"out of bounds", "index out of range", "index out of bounds"},
         "Index out of bounds",
         "The requested index is outside the available elements.",
         "For an array of length `n`, valid indexes are from `0` through `n - 1`; check the length before indexing.",
         "when i >= 0 and i < len(items) {\n  out items[i]\n}"},
        {{"typeerror", "type error", "expects ", "must be a number", "cannot assign"},
         "Type mismatch",
         "An operation or function received a value of a different type than it supports.",
         "Check the reported argument or value, then convert it explicitly or pass the expected type.",
         "out str(42)"},
        {{"module not found", "could not find module", "could not resolve",
          "failed to resolve module"},
         "Module not found",
         "The import path could not be resolved to a module file.",
         "Check the path spelling and extension, and verify that the module is in the script directory, `lib/`, or the configured EZ library location.",
         "use \"./helpers.ez\""},
        {{"unexpected token", "expected expression", "parse error", "expected '}'"},
         "Syntax error",
         "The parser found a token that does not fit the language grammar at that location.",
         "Check the line and nearby lines for missing delimiters, an incomplete expression, or a misplaced keyword.",
         "task greet(name) {\n  give \"Hello \" + name\n}"},
        {{"recursionerror", "maximum call depth", "stack overflow"},
         "Maximum call depth",
         "Tasks called each other too many times, usually because recursion did not reach a stopping condition.",
         "Add or correct a base case and verify that each recursive call moves toward it.",
         "task countDown(n) {\n  when n <= 0 { give 0 }\n  give countDown(n - 1)\n}"}
    };
    return explanations;
}

static void showExplanationList() {
    std::cout << "Recognized error categories:\n";
    for (const auto& explanation : errorExplanations()) {
        std::cout << "  " << explanation.title << '\n';
    }
}

static bool showExplanation(const std::string& query) {
    const std::string normalizedQuery = lowercaseAscii(query);
    for (const auto& explanation : errorExplanations()) {
        for (const auto& marker : explanation.matches) {
            if (normalizedQuery.find(marker) == std::string::npos) continue;
            std::cout << "## " << explanation.title << "\n\n"
                      << explanation.detail << "\n\n"
                      << "What to try: " << explanation.fix << "\n\n"
                      << "Example:\n```ez\n" << explanation.example << "\n```\n";
            return true;
        }
    }
    return false;
}

static int runDoctor() {
    std::cout << "EZ doctor — " << EZ_VERSION_STRING << "\n";
    size_t errors = 0;
    size_t warnings = 0;

    const fs::path executableDir(ezExeDir());
    std::error_code ec;
    if (fs::is_directory(executableDir, ec) && !ec) {
        std::cout << "[OK] Executable directory: " << executableDir.string() << '\n';
    } else {
        std::cout << "[ERROR] Executable directory is unavailable: "
                  << executableDir.string();
        if (ec) std::cout << " (" << ec.message() << ")";
        std::cout << '\n';
        ++errors;
    }

    const size_t documentedEntries = builtinDocSections().size();
    if (documentedEntries > 0) {
        std::cout << "[OK] Embedded builtin/API docs: "
                  << documentedEntries << " entries\n";
    } else {
        std::cout << "[ERROR] Embedded builtin/API documentation is empty\n";
        ++errors;
    }

    const fs::path libraryDir(ezLibBase());
    ec.clear();
    if (fs::is_directory(libraryDir, ec) && !ec) {
        size_t moduleDirectories = 0;
        std::error_code iterationError;
        for (fs::directory_iterator it(libraryDir, iterationError), end;
             !iterationError && it != end; it.increment(iterationError)) {
            std::error_code entryError;
            const bool isDirectory = it->is_directory(entryError);
            if (entryError) {
                iterationError = entryError;
                break;
            }
            if (isDirectory) ++moduleDirectories;
        }
        if (iterationError) {
            std::cout << "[WARN] Standard-library directory exists, but its contents could not be fully checked: "
                      << iterationError.message() << '\n';
            ++warnings;
        } else {
            std::cout << "[OK] Standard-library directory: " << libraryDir.string()
                      << " (" << moduleDirectories << " module directories)\n";
        }
    } else {
        if (ec) {
            std::cout << "[WARN] Could not inspect standard-library directory: "
                      << libraryDir.string() << " (" << ec.message() << ")\n";
        } else {
            std::cout << "[WARN] Standard-library directory not found: "
                      << libraryDir.string() << " (some `use` imports may fail)\n";
        }
        ++warnings;
    }

    std::cout << "[INFO] Package install location: " << ezLibBaseNoSlash() << '\n';
    if (errors == 0) {
        std::cout << (warnings == 0 ? "No problems detected.\n"
                                    : "Core interpreter checks passed with warnings.\n");
        return 0;
    }
    std::cout << errors << " required check(s) failed.\n";
    return 1;
}

static size_t editDistance(const std::string& a, const std::string& b) {
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t diagonal = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            size_t above = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1,
                               diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diagonal = above;
        }
    }
    return row[b.size()];
}

static std::string closestCommand(const std::string& unknown) {
    static const std::vector<std::string> commands = {
        "bundle", "config", "doc", "doctor", "explain", "help", "info", "init", "install", "list",
        "login", "logout", "permissions", "publish", "register", "search",
        "test", "uninstall", "unyank", "version", "whoami", "yank"
    };
    std::string closest;
    size_t best = 3;
    for (const auto& candidate : commands) {
        size_t distance = editDistance(unknown, candidate);
        if (distance < best) {
            best = distance;
            closest = candidate;
        }
    }
    return closest;
}

// Defined in runtime/Runtime.cpp. String interning is opt-in per thread and only
// the main thread may opt in: the pool is thread_local but the strings it hands
// out escape the thread, so tearing one down at thread exit crashes the process.
void ez_enable_string_interning();

int cli_main(int argc, char* argv[]) {
    // Ensure UTF-8 output for emojis and special characters on Windows consoles
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    // This is the main thread; its pool is destroyed at process exit like any
    // other global, so interning here is safe. Every other thread -- spawn
    // workers, Timer callbacks, and the web server's threads inside
    // http_accel.dll -- leaves interning off and allocates strings directly.
    ez_enable_string_interning();

    signal(SIGSEGV, signalHandler);
    signal(SIGABRT, signalHandler);
    std::set_terminate(terminateHandler);
#ifdef _WIN32
    AddVectoredExceptionHandler(1, VectoredHandler);
#endif

    
    // Check for appended VFS payload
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
    if (hasPath) {
        std::ifstream exeFile(exePath, std::ios::binary | std::ios::ate);
        if (exeFile.is_open()) {
            std::streamsize size = exeFile.tellg();
            if (size > 10) {
                exeFile.seekg(-10, std::ios::end);
                char magic[7] = {0};
                uint32_t vfsSize = 0;
                exeFile.read((char*)&vfsSize, 4);
                exeFile.read(magic, 6);
                if (std::string(magic) == "EZPKV1") {
                    exeFile.seekg(-10 - (std::streamoff)vfsSize, std::ios::end);
                    uint32_t numFiles = 0;
                    exeFile.read((char*)&numFiles, 4);
                    for (uint32_t i = 0; i < numFiles; i++) {
                        uint32_t nameLen = 0;
                        exeFile.read((char*)&nameLen, 4);
                        std::string name(nameLen, '\0');
                        exeFile.read(&name[0], nameLen);
                        
                        uint32_t fileLen = 0;
                        exeFile.read((char*)&fileLen, 4);
                        std::string content(fileLen, '\0');
                        exeFile.read(&content[0], fileLen);
                        
                        // Native libraries embedded by `ez bundle --static`
                        // and the search path baked in by `--dll-path` are
                        // not source files: hand them to the resolver.
                        if (name.rfind("__dll__/", 0) == 0) {
                            DllResolver::addEmbedded(name.substr(8), std::move(content));
                        } else if (name == "__dllpath__") {
                            std::string exeDir = parentDirOf(exePath);
                            std::stringstream ss(content);
                            std::string line;
                            while (std::getline(ss, line)) {
                                if (line.empty()) continue;
                                // Relative entries are relative to the exe, not
                                // to wherever it is launched from.
                                bool abs = fs::path(line).is_absolute();
                                DllResolver::addSearchDir(abs ? line : exeDir + "/" + line);
                            }
                        } else {
                            BytecodeCompiler::virtualFileSystem[name] = std::move(content);
                        }
                    }
                    DllResolver::setScriptDir(parentDirOf(exePath));
                    if (BytecodeCompiler::virtualFileSystem.count("__main__.ez")) {
                        // A bundled program owns the whole command line: there
                        // is no script path to skip and no interpreter flags to
                        // strip, so every argument is the program's own.
                        g_scriptName = exePath;
                        g_scriptArgs.clear();
                        for (int i = 1; i < argc; i++) g_scriptArgs.push_back(argv[i]);
                        runFromSource(BytecodeCompiler::virtualFileSystem["__main__.ez"], "__main__.ez");
                        return 0;
                    }
                }
            }
        }
    }
    
    if (argc > 1) {
        int argStart = 1;
        bool leadingTrace = false;
        while (argStart < argc) {
            std::string a = argv[argStart];
            if (a == "--trace" || a == "-trace") {
                leadingTrace = true;
                argStart++;
            } else if (a == "--debug" || a == "-debug") {
                g_debugMode = true;
                argStart++;
            } else if (a == "--no-contracts") {
                g_disableContracts = true;
                argStart++;
            } else if (a == "--no-typecheck") {
                g_disableTypeCheck = true;
                argStart++;
            } else if (a == "--ignore-version") {
                ezver::ignoreRequirement() = true;
                argStart++;
            } else if (a == "--no-warnings" || a == "-W" || a == "-no-warnings") {
                g_noWarnings = true;
                BytecodeCompiler::suppressWarnings = true;
                argStart++;
            } else if (parseSecurityOption(a)) {
                argStart++;
            } else if (parseDllOption(a, argc, argv, argStart)) {
                argStart++;
            } else {
                break;
            }
        }

        if (argStart >= argc) {
            runRepl(leadingTrace);
            return 0;
        }

        const int commandIndex = argStart;
        const int firstCommandArg = commandIndex + 1;
        std::string cmd = argv[commandIndex];

        if (cmd == "help") {
            if (firstCommandArg < argc) showCommandHelp(argv[firstCommandArg]);
            else showHelp();
            return 0;
        }

        if (cmd == "doc") {
            if (firstCommandArg >= argc) {
                std::cerr << "Usage: ez doc <builtin> | ez doc <file.ez>:<task> | ez doc --list\n";
                return 2;
            }
            const std::string docTarget = argv[firstCommandArg];
            if (firstCommandArg + 1 < argc) {
                std::cerr << "Unexpected extra argument: " << argv[firstCommandArg + 1] << "\n"
                          << "Usage: ez doc <builtin> | ez doc <file.ez>:<task> | ez doc --list\n";
                return 2;
            }
            if (docTarget == "--help" || docTarget == "-h") {
                showCommandHelp("doc");
                return 0;
            }
            if (docTarget == "--list" || docTarget == "-l") {
                showBuiltinDocList();
                return 0;
            }
            std::string error;
            if (showDocTarget(docTarget, error)) return 0;
            std::cerr << error << '\n';
            return 1;
        }

        static const std::unordered_set<std::string> helpableCommands = {
            "install", "i", "add", "uninstall", "remove", "rm", "search",
            "info", "show", "bundle", "permissions", "perm", "test",
            "--test", "init", "doc", "doctor", "explain", "watch",
            "--watch", "-w", "-c", "--eval", "-e", "version", "--version",
            "-v", "list", "ls", "publish", "yank", "unyank", "login",
            "register", "signup", "logout", "whoami", "config", "help"
        };
        if (helpableCommands.count(cmd) && firstCommandArg < argc &&
            (std::string(argv[firstCommandArg]) == "--help" ||
             std::string(argv[firstCommandArg]) == "-h")) {
            showCommandHelp(cmd);
            return 0;
        }

        if (cmd == "doctor") {
            if (firstCommandArg < argc) {
                std::cerr << "Usage: ez doctor\n";
                return 2;
            }
            return runDoctor();
        }

        if (cmd == "explain") {
            if (firstCommandArg >= argc) {
                std::cerr << "Usage: ez explain <error message> | ez explain --list\n";
                return 2;
            }
            if (std::string(argv[firstCommandArg]) == "--list") {
                if (firstCommandArg + 1 < argc) {
                    std::cerr << "ez explain --list does not accept additional arguments\n";
                    return 2;
                }
                showExplanationList();
                return 0;
            }
            std::string query;
            for (int i = firstCommandArg; i < argc; ++i) {
                if (!query.empty()) query += ' ';
                query += argv[i];
            }
            if (showExplanation(query)) return 0;
            std::cerr << "No built-in explanation matched that message. "
                         "Run 'ez explain --list' to see supported categories.\n";
            return 1;
        }

        // Answered from the binary alone, so it is checked before anything
        // that touches the filesystem. Without this the argument falls through
        // to the run-a-script branch and fails with
        // "Could not open file '--version'".
        if (cmd == "--version" || cmd == "-v" || cmd == "version") {
            showVersion();
            return 0;
        }

        if (cmd == "-c" || cmd == "--eval" || cmd == "-e") {
            if (argStart + 1 >= argc) {
                std::cerr << "Argument expected for the -c option" << std::endl;
                std::cerr << "Usage: ez -c <code> [args...]" << std::endl;
                return 2;
            }
            std::string code = argv[argStart + 1];
            g_scriptName = "-c";
            g_scriptArgs.clear();
            bool traceExecution = leadingTrace;
            bool passThrough = false;
            for (int i = argStart + 2; i < argc; i++) {
                std::string arg = argv[i];
                if (passThrough) {
                    g_scriptArgs.push_back(arg);
                } else if (arg == "--") {
                    passThrough = true;
                } else if (arg == "--trace") {
                    traceExecution = true;
                } else if (arg == "--debug") {
                    g_debugMode = true;
                } else if (arg == "--no-contracts") {
                    g_disableContracts = true;
                } else if (arg == "--no-typecheck") {
                    g_disableTypeCheck = true;
                } else if (arg == "--ignore-version") {
                    ezver::ignoreRequirement() = true;
                } else if (arg == "--no-warnings" || arg == "-W" || arg == "-no-warnings") {
                    g_noWarnings = true;
                    BytecodeCompiler::suppressWarnings = true;
                } else if (parseSecurityOption(arg)) {
                    // Security option processed
                } else if (parseDllOption(arg, argc, argv, i)) {
                    // --dll-path processed
                } else {
                    g_scriptArgs.push_back(arg);
                }
            }
            runFromSource(code, "<string>", traceExecution);
            return 0;
        }

        if (cmd == "--watch" || cmd == "-w" || cmd == "watch") {
            if (firstCommandArg >= argc) {
                std::cerr << "Argument expected for watch mode" << std::endl;
                std::cerr << "Usage: ez --watch <file.ez> [args...]" << std::endl;
                return 2;
            }
            std::string targetScript = argv[firstCommandArg];
            std::vector<std::string> extraArgs;
            for (int i = firstCommandArg + 1; i < argc; i++) {
                extraArgs.push_back(argv[i]);
            }
            runWatch(targetScript, extraArgs);
            return 0;
        }

        if (cmd == "install" || cmd == "i" || cmd == "add") {
            PackageManager pm;
            // --force permits replacing a directory ez did not put there;
            // --local installs into the current directory's lib/ instead of
            // the shared interpreter library.
            std::vector<std::string> names;
            for (int i = firstCommandArg; i < argc; i++) {
                std::string arg = argv[i];
                if (arg == "--force" || arg == "-f") pm.setForce(true);
                else if (arg == "--local" || arg == "-L") pm.setLocal(true);
                else if (!arg.empty() && arg[0] == '-') {
                    std::cerr << "Unknown install option: " << arg << "\n"
                              << "Run 'ez help install' for valid options.\n";
                    return 2;
                }
                else names.push_back(arg);
            }
            // `ez install` with no package installs what package.ez declares;
            // with one, it adds that package and records it there.
            if (names.empty()) return pm.installAll() ? 0 : 1;
            bool allOk = true;
            for (const auto& name : names) {
                if (!pm.installOne(name)) allOk = false;
            }
            return allOk ? 0 : 1;
        }
        else if (cmd == "uninstall" || cmd == "remove" || cmd == "rm") {
            bool local = false;
            std::string target;
            for (int i = firstCommandArg; i < argc; i++) {
                std::string arg = argv[i];
                if (arg == "--local" || arg == "-L") local = true;
                else if (!arg.empty() && arg[0] == '-') {
                    std::cerr << "Unknown uninstall option: " << arg << "\n";
                    return 2;
                }
                else if (target.empty()) target = arg;
            }
            if (target.empty()) {
                std::cerr << "Usage: ez uninstall [--local] <package>" << std::endl;
                return 2;
            }
            PackageManager pm;
            pm.setLocal(local);
            return pm.uninstall(target) ? 0 : 1;
        }
        else if (cmd == "search") {
            if (firstCommandArg >= argc) {
                std::cerr << "Usage: ez search <query>" << std::endl;
                return 2;
            }
            std::string query = argv[firstCommandArg];
            for (int i = firstCommandArg + 1; i < argc; i++) query += " " + std::string(argv[i]);
            PackageManager pm;
            return pm.search(query) ? 0 : 1;
        }
        else if (cmd == "info" || cmd == "show") {
            if (firstCommandArg >= argc) {
                std::cerr << "Usage: ez info <package>" << std::endl;
                return 2;
            }
            PackageManager pm;
            return pm.info(argv[firstCommandArg]) ? 0 : 1;
        }
        else if (cmd == "publish") {
            PackageManager pm(".");
            return pm.publish() ? 0 : 1;
        }
        else if (cmd == "yank" || cmd == "unyank") {
            if (firstCommandArg >= argc) {
                std::cerr << "Usage: ez " << cmd << " <package>@<version>" << std::endl;
                return 2;
            }
            PackageManager pm;
            return pm.yank(argv[firstCommandArg], cmd == "yank") ? 0 : 1;
        }
        else if (cmd == "login") {
            PackageManager pm;
            std::string user, pass;
            if (argc >= firstCommandArg + 2) {
                user = argv[firstCommandArg];
                pass = argv[firstCommandArg + 1];
            } else {
                std::cout << "Username: " << std::flush;
                std::getline(std::cin, user);
                std::cout << "Password: " << std::flush;
                pass = readHiddenLine();
            }
            return pm.login(user, pass) ? 0 : 1;
        }
        else if (cmd == "register" || cmd == "signup") {
            PackageManager pm;
            std::string user, email, pass;
            std::cout << "Username: " << std::flush;  std::getline(std::cin, user);
            std::cout << "Email:    " << std::flush;  std::getline(std::cin, email);
            std::cout << "Password: " << std::flush;  pass = readHiddenLine();
            return pm.registerAccount(user, email, pass) ? 0 : 1;
        }
        else if (cmd == "logout") {
            PackageManager pm;
            return pm.logout() ? 0 : 1;
        }
        else if (cmd == "whoami") {
            PackageManager pm;
            return pm.whoami() ? 0 : 1;
        }
        else if (cmd == "config") {
            if (argc >= firstCommandArg + 2 && std::string(argv[firstCommandArg]) == "registry") {
                if (!ezreg::setRegistryUrl(argv[firstCommandArg + 1])) {
                    std::cerr << "Could not write " << ezreg::configPath() << std::endl;
                    return 1;
                }
                std::cout << "Registry set to " << ezreg::registryUrl() << std::endl;
                return 0;
            }
            if (argc > firstCommandArg && std::string(argv[firstCommandArg]) == "registry") {
                std::cout << ezreg::registryUrl() << std::endl;
                return 0;
            }
            std::cerr << "Usage: ez config registry [url]" << std::endl;
            return 2;
        }
        else if (cmd == "init") {
            if (firstCommandArg >= argc) {
                std::cerr << "Usage: ez init <name>" << std::endl;
                return 2;
            }
            PackageManager pm(".");
            return pm.initPackage(argv[firstCommandArg]) ? 0 : 1;
        }
        else if (cmd == "list" || cmd == "ls") {
            PackageManager pm;
            for (int i = firstCommandArg; i < argc; i++) {
                std::string arg = argv[i];
                if (arg == "--local" || arg == "-L") pm.setLocal(true);
            }
            pm.listInstalled();
            return 0;
        }
        else if (cmd == "bundle") {
            if (firstCommandArg >= argc) {
                std::cerr << "Usage: ez bundle <entry_script.ez> [output.exe] [options]" << std::endl;
                std::cerr << "Run 'ez help bundle' for options." << std::endl;
                return 2;
            }
            std::string entryScript = argv[firstCommandArg];
            std::string outputExe;
            bool isGui = false;
            std::string iconPath = "";
            BundleDllOptions dllOpts;
            bool sawStatic = false, sawDynamic = false;
            
            for (int i = firstCommandArg + 1; i < argc; i++) {
                std::string arg = argv[i];
                if (arg == "--gui") {
                    isGui = true;
                } else if (arg == "--icon" && i + 1 < argc) {
                    iconPath = argv[++i];
                } else if (arg == "--static") {
                    sawStatic = true;
                } else if (arg == "--dynamic") {
                    sawDynamic = true;
                } else if (arg == "--dll" && i + 1 < argc) {
                    dllOpts.extraDlls.push_back(argv[++i]);
                    sawStatic = true; // an explicit DLL is only meaningful embedded
                } else if (arg == "--dll-path" && i + 1 < argc) {
                    dllOpts.searchDirs.push_back(argv[++i]);
                } else if (arg.rfind("--dll-path=", 0) == 0) {
                    dllOpts.searchDirs.push_back(arg.substr(11));
                } else if (arg == "--dll" || arg == "--dll-path" || arg == "--icon") {
                    std::cerr << "Argument expected for " << arg << std::endl;
                    return 2;
                } else if (outputExe.empty()) {
                    outputExe = arg;
                } else {
                    std::cerr << "Unknown bundle option or extra argument: " << arg << std::endl;
                    std::cerr << "Run 'ez bundle --help' for usage." << std::endl;
                    return 1;
                }
            }
            
            if (outputExe.empty()) {
                outputExe = entryScript;
                size_t dot = outputExe.find_last_of(".");
                if (dot != std::string::npos) outputExe = outputExe.substr(0, dot);
                outputExe += ".exe";
            }
            if (sawStatic && sawDynamic) {
                std::cerr << "Error: --static and --dynamic are mutually exclusive." << std::endl;
                return 1;
            }
            dllOpts.embedDlls = sawStatic;
            return bundleFile(entryScript, outputExe, isGui, iconPath, dllOpts) ? 0 : 1;
        }
        else if (cmd == "permissions" || cmd == "perm") {
            if (firstCommandArg >= argc) {
                std::cerr << "Usage: ez permissions <script.ez>" << std::endl;
                return 2;
            }
            std::string targetScript = argv[firstCommandArg];
            if (!fs::exists(targetScript)) {
                std::cerr << "Error: File '" << targetScript << "' not found." << std::endl;
                return 1;
            }
            PermissionReport report = PermissionScanner::scan(targetScript);
            std::cout << report.generateReportText() << std::endl;
            return 0;
        }
        else if (cmd == "--help" || cmd == "-h") {
            showHelp();
            return 0;
        }
        else if (cmd == "test" || cmd == "--test") {
            if (firstCommandArg >= argc) {
                std::cerr << "Usage: ez test <script.ez> [options] [args...]" << std::endl;
                return 2;
            }
            g_isTestMode = true;
            std::string scriptPath = argv[firstCommandArg];
            g_scriptName = scriptPath;
            bool traceExecution = false;
            bool isWatchMode = false;
            
            for (int i = firstCommandArg + 1; i < argc; i++) {
                std::string arg = argv[i];
                if (arg == "--trace") traceExecution = true;
                else if (arg == "--debug") g_debugMode = true;
                else if (arg == "--no-contracts") g_disableContracts = true;
                else if (arg == "--no-typecheck") g_disableTypeCheck = true;
                else if (arg == "--ignore-version") ezver::ignoreRequirement() = true;
                else if (arg == "--watch" || arg == "-w") isWatchMode = true;
                else if (parseDllOption(arg, argc, argv, i)) {}
                else g_scriptArgs.push_back(arg);
            }
            DllResolver::setScriptDir(parentDirOf(scriptPath));
            
            if (isWatchMode) {
                std::vector<std::string> watchArgs;
                watchArgs.push_back("--test");
                watchArgs.push_back(scriptPath);
                for (const auto& a : g_scriptArgs) watchArgs.push_back(a);
                runWatch("ez", watchArgs); // Or pass full args
                return 0;
            }
            
            runFile(scriptPath, traceExecution);
            return 0;
        }
        else {
            if (!cmd.empty() && cmd[0] == '-') {
                std::cerr << "Unknown option: " << cmd << "\n"
                          << "Run 'ez --help' to see valid options.\n";
                return 2;
            }
            if (cmd.find_first_of("/\\.") == std::string::npos && !fs::exists(cmd)) {
                std::string suggestion = closestCommand(cmd);
                if (!suggestion.empty()) {
                    std::cerr << "Unknown command or script '" << cmd << "'. Did you mean '"
                              << suggestion << "'?\n"
                              << "Use 'ez help " << suggestion << "' for command help.\n";
                    return 2;
                }
            }
            bool traceExecution = leadingTrace;
            bool compileToEzc = false;
            bool dumpToEzasm = false;
            bool isWatchMode = false;

            // Anything that is not an interpreter flag belongs to the script.
            //
            // `--` ends interpreter options: everything after it is passed
            // through verbatim, so a program can accept `--trace` of its own
            // without the interpreter swallowing it.
            g_scriptName = cmd;
            g_scriptArgs.clear();
            bool passThrough = false;
            for (int i = argStart + 1; i < argc; i++) {
                std::string arg = argv[i];
                if (passThrough) {
                    g_scriptArgs.push_back(arg);
                } else if (arg == "--") {
                    passThrough = true;
                } else if (arg == "--trace") {
                    traceExecution = true;
                } else if (arg == "--debug") {
                    g_debugMode = true;
                } else if (arg == "--watch" || arg == "-w") {
                    isWatchMode = true;
                } else if (arg == "--compile" || arg == "--ezc") {
                    compileToEzc = true;
                } else if (arg == "--dump" || arg == "-d" || arg == "--ezasm") {
                    dumpToEzasm = true;
                } else if (arg == "--no-contracts") {
                    g_disableContracts = true;
                } else if (arg == "--no-typecheck") {
                    g_disableTypeCheck = true;
                } else if (arg == "--ignore-version") {
                    ezver::ignoreRequirement() = true;
                } else if (arg == "--no-warnings" || arg == "-W" || arg == "-no-warnings") {
                    g_noWarnings = true;
                    BytecodeCompiler::suppressWarnings = true;
                } else if (parseSecurityOption(arg)) {
                    // Security option processed
                } else if (parseDllOption(arg, argc, argv, i)) {
                    // --dll-path processed
                } else {
                    g_scriptArgs.push_back(arg);
                }
            }
            DllResolver::setScriptDir(parentDirOf(cmd));

            if (isWatchMode) {
                std::vector<std::string> watchArgs;
                if (traceExecution) watchArgs.push_back("--trace");
                if (g_debugMode) watchArgs.push_back("--debug");
                if (g_disableContracts) watchArgs.push_back("--no-contracts");
                if (g_disableTypeCheck) watchArgs.push_back("--no-typecheck");
                if (ezver::ignoreRequirement()) watchArgs.push_back("--ignore-version");
                if (g_noWarnings) watchArgs.push_back("--no-warnings");
                for (const auto& d : DllResolver::cliSearchDirs()) watchArgs.push_back("--dll-path=" + d);
                for (const auto& a : g_scriptArgs) watchArgs.push_back(a);
                runWatch(cmd, watchArgs);
                return 0;
            }

            if (compileToEzc) {
                compileFileToEzc(cmd);
            } else if (dumpToEzasm) {
                dumpFileToEzasm(cmd);
            } else {
                runFile(cmd, traceExecution);
            }
            return 0;
        }
    }
    
    bool traceExecution = false;
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--trace") {
            traceExecution = true;
        } else if (arg == "--debug") {
            g_debugMode = true;
        } else if (arg == "--no-contracts") {
            g_disableContracts = true;
        } else if (arg == "--no-typecheck") {
            g_disableTypeCheck = true;
        } else if (arg == "--no-warnings" || arg == "-W" || arg == "-no-warnings") {
            g_noWarnings = true;
            BytecodeCompiler::suppressWarnings = true;
        }
    }
    runRepl(traceExecution);
    return 0;
}
