#include "cli/CLI.h"
extern bool g_disableContracts;
extern bool g_disableTypeCheck;
extern bool g_debugMode;
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <cstdlib>
#include <csignal>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <cerrno>
#include <cctype>
#include <cstddef>
#include <cstdio>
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
#ifdef _WIN32
#include <windows.h>
#include <conio.h>
#include <io.h>
#else
#include <termios.h>
#include <sys/select.h>
#include <unistd.h>
#endif
#include <cstdint>

namespace {

struct ReplInputState {
    std::vector<char> delimiters;
    char quote = '\0';
    bool escaped = false;
    bool comment = false;

    void consume(const std::string& line) {
        comment = false;
        for (size_t i = 0; i < line.size(); ++i) {
            char c = line[i];
            if (comment) continue;

            if (quote != '\0') {
                if (escaped) {
                    escaped = false;
                } else if (c == '\\') {
                    escaped = true;
                } else if (c == quote) {
                    quote = '\0';
                }
                continue;
            }

            if (c == '#') {
                comment = true;
            } else if (c == '"' || c == '\'') {
                quote = c;
            } else if (c == '{' || c == '(' || c == '[') {
                delimiters.push_back(c);
            } else if (c == '}' || c == ')' || c == ']') {
                char expected = c == '}' ? '{' : (c == ')' ? '(' : '[');
                if (!delimiters.empty() && delimiters.back() == expected) {
                    delimiters.pop_back();
                } else {
                    // Keep the mismatch visible to the lexer/parser instead
                    // of suppressing execution indefinitely.
                    delimiters.clear();
                }
            }
        }
    }

    bool needsMoreInput() const {
        return quote != '\0' || !delimiters.empty();
    }

    void reset() {
        delimiters.clear();
        quote = '\0';
        escaped = false;
        comment = false;
    }
};

enum class ReplReadResult { Line, EndOfInput, Interrupted };

bool replInputIsTerminal() {
#ifdef _WIN32
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(STDIN_FILENO) != 0;
#endif
}

bool replOutputIsTerminal() {
#ifdef _WIN32
    DWORD mode = 0;
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    return output != INVALID_HANDLE_VALUE && GetConsoleMode(output, &mode);
#else
    return isatty(STDOUT_FILENO) != 0;
#endif
}

bool enableReplVirtualTerminal() {
#ifdef _WIN32
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (output == INVALID_HANDLE_VALUE || !GetConsoleMode(output, &mode)) return false;
    return SetConsoleMode(output, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
#else
    return true;
#endif
}

std::string editPrompt(bool continuation, bool color) {
    const std::string plain = continuation ? "... " : ">>> ";
    if (!color) return plain;
    return (continuation ? "\x1b[33m" : "\x1b[36m") + plain + "\x1b[0m";
}

void redrawReplLine(const std::string& prompt, const std::string& line,
                    size_t cursor, bool ansi) {
    std::cout << '\r' << prompt << line;
    if (ansi) std::cout << "\x1b[K";
    if (cursor < line.size()) {
        std::cout << "\x1b[" << (line.size() - cursor) << 'D';
    }
    std::cout.flush();
}

ReplReadResult readInteractiveLine(const std::string& prompt,
                                   const std::vector<std::string>& history,
                                   std::vector<std::string>& candidates,
                                   bool ansi,
                                   std::string& result) {
    result.clear();
    size_t cursor = 0;
    size_t historyIndex = history.size();
    std::string historyDraft;
    std::cout << prompt << std::flush;

    auto replaceHistory = [&](size_t index) {
        if (historyIndex == history.size()) historyDraft = result;
        historyIndex = index;
        result = historyIndex == history.size() ? historyDraft : history[historyIndex];
        cursor = result.size();
        redrawReplLine(prompt, result, cursor, ansi);
    };

    auto moveLeft = [&]() {
        if (cursor == 0) return;
        --cursor;
        while (cursor > 0 &&
               (static_cast<unsigned char>(result[cursor]) & 0xC0) == 0x80) {
            --cursor;
        }
        std::cout << "\x1b[1D" << std::flush;
    };

    auto moveRight = [&]() {
        if (cursor >= result.size()) return;
        ++cursor;
        while (cursor < result.size() &&
               (static_cast<unsigned char>(result[cursor]) & 0xC0) == 0x80) {
            ++cursor;
        }
        std::cout << "\x1b[1C" << std::flush;
    };

    auto deleteAtCursor = [&]() {
        if (cursor >= result.size()) return;
        size_t end = cursor + 1;
        while (end < result.size() &&
               (static_cast<unsigned char>(result[end]) & 0xC0) == 0x80) {
            ++end;
        }
        result.erase(cursor, end - cursor);
        redrawReplLine(prompt, result, cursor, ansi);
    };

#ifndef _WIN32
    auto readEscapeByte = [](unsigned char& byte) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(STDIN_FILENO, &readSet);
        timeval timeout{};
        timeout.tv_usec = 50000;
        if (select(STDIN_FILENO + 1, &readSet, nullptr, nullptr, &timeout) <= 0) {
            return false;
        }
        return read(STDIN_FILENO, &byte, 1) == 1;
    };
#endif

    auto complete = [&]() {
        size_t wordStart = cursor;
        while (wordStart > 0) {
            unsigned char c = static_cast<unsigned char>(result[wordStart - 1]);
            if (std::isalnum(c) || c == '_' || c == ':') --wordStart;
            else break;
        }
        std::string prefix = result.substr(wordStart, cursor - wordStart);
        std::vector<std::string> matches;
        for (const auto& candidate : candidates) {
            if (candidate.compare(0, prefix.size(), prefix) == 0) {
                matches.push_back(candidate);
            }
        }
        if (matches.empty()) {
            std::cout << '\a' << std::flush;
            return;
        }
        std::sort(matches.begin(), matches.end());
        matches.erase(std::unique(matches.begin(), matches.end()), matches.end());
        if (matches.size() == 1) {
            result.replace(wordStart, cursor - wordStart, matches.front());
            cursor = wordStart + matches.front().size();
            redrawReplLine(prompt, result, cursor, ansi);
            return;
        }
        size_t common = prefix.size();
        while (common < matches.front().size()) {
            char c = matches.front()[common];
            if (std::all_of(matches.begin() + 1, matches.end(),
                            [common, c](const std::string& item) {
                                return item.size() > common && item[common] == c;
                            })) {
                ++common;
            } else {
                break;
            }
        }
        if (common > prefix.size()) {
            result.replace(wordStart, cursor - wordStart, matches.front().substr(0, common));
            cursor = wordStart + common;
        }
        std::cout << "\r\n";
        for (size_t i = 0; i < matches.size(); ++i) {
            if (i) std::cout << "  ";
            std::cout << matches[i];
        }
        std::cout << "\r\n";
        redrawReplLine(prompt, result, cursor, ansi);
    };

#ifdef _WIN32
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD oldMode = 0;
    bool restoreMode = input != INVALID_HANDLE_VALUE && GetConsoleMode(input, &oldMode);
    if (restoreMode) {
        DWORD mode = oldMode & ~(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT);
        SetConsoleMode(input, mode);
    }
    auto restore = [&]() {
        if (restoreMode) SetConsoleMode(input, oldMode);
    };
#else
    termios oldMode{};
    bool restoreMode = tcgetattr(STDIN_FILENO, &oldMode) == 0;
    if (restoreMode) {
        termios mode = oldMode;
        mode.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO | ISIG));
        mode.c_cc[VMIN] = 1;
        mode.c_cc[VTIME] = 0;
        tcsetattr(STDIN_FILENO, TCSANOW, &mode);
    }
    auto restore = [&]() {
        if (restoreMode) tcsetattr(STDIN_FILENO, TCSANOW, &oldMode);
    };
#endif

    auto handleCharacter = [&](unsigned char c) -> ReplReadResult {
        if (c == '\r' || c == '\n') {
            restore();
            std::cout << "\r\n";
            return ReplReadResult::Line;
        }
        if (c == 3) {
            restore();
            std::cout << "\r\n^C\r\n";
            result.clear();
            return ReplReadResult::Interrupted;
        }
        if (c == 4) {
            restore();
            std::cout << "\r\n";
            return result.empty() ? ReplReadResult::EndOfInput : ReplReadResult::Line;
        }
        if (c == '\t') {
            complete();
        } else if (c == 8 || c == 127) {
            if (cursor > 0) {
                size_t eraseStart = cursor - 1;
                while (eraseStart > 0 &&
                       (static_cast<unsigned char>(result[eraseStart]) & 0xC0) == 0x80) {
                    --eraseStart;
                }
                result.erase(eraseStart, cursor - eraseStart);
                cursor = eraseStart;
                redrawReplLine(prompt, result, cursor, ansi);
            }
        } else if (c >= 32) {
            result.insert(result.begin() + static_cast<std::ptrdiff_t>(cursor), static_cast<char>(c));
            ++cursor;
            redrawReplLine(prompt, result, cursor, ansi);
        }
        return ReplReadResult::Line;
    };

    while (true) {
#ifdef _WIN32
        int c = _getch();
        if (c == 0 || c == 224) {
            int key = _getch();
            if (key == 72 && historyIndex > 0) replaceHistory(historyIndex - 1);
            else if (key == 80 && historyIndex < history.size()) replaceHistory(historyIndex + 1);
            else if (key == 75) moveLeft();
            else if (key == 77) moveRight();
            else if (key == 71) { cursor = 0; redrawReplLine(prompt, result, cursor, ansi); }
            else if (key == 79) { cursor = result.size(); redrawReplLine(prompt, result, cursor, ansi); }
            else if (key == 83) deleteAtCursor();
            continue;
        }
#else
        unsigned char c = 0;
        ssize_t count = read(STDIN_FILENO, &c, 1);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            restore();
            std::cout << "\r\n";
            return ReplReadResult::EndOfInput;
        }
        if (c == 27) {
            unsigned char prefix = 0;
            if (readEscapeByte(prefix) && prefix == '[') {
                unsigned char key = 0;
                if (readEscapeByte(key)) {
                    if (key == 'A' && historyIndex > 0) replaceHistory(historyIndex - 1);
                    else if (key == 'B' && historyIndex < history.size()) replaceHistory(historyIndex + 1);
                    else if (key == 'C') moveRight();
                    else if (key == 'D') moveLeft();
                    else if (key == 'H') { cursor = 0; redrawReplLine(prompt, result, cursor, ansi); }
                    else if (key == 'F') { cursor = result.size(); redrawReplLine(prompt, result, cursor, ansi); }
                    else if (key == '3') {
                        unsigned char terminator = 0;
                        if (readEscapeByte(terminator) && terminator == '~') {
                            deleteAtCursor();
                        }
                    }
                }
            }
            continue;
        }
#endif
        ReplReadResult status = handleCharacter(static_cast<unsigned char>(c));
        if (c == '\r' || c == '\n' || c == 3 || c == 4) return status;
    }
}

} // namespace





void runRepl(bool traceExecution) {
    const bool interactive = replInputIsTerminal() && replOutputIsTerminal();
    const bool ansi = interactive && enableReplVirtualTerminal();
    const bool color = ansi && std::getenv("NO_COLOR") == nullptr;
    if (interactive) {
        std::cout << "EZ Language Interpreter\n"
                     "Type :help for REPL commands.\n\n";
    }

    std::shared_ptr<Environment> globalEnv;
    std::shared_ptr<BytecodeVM> vm;
    std::unique_ptr<ASTArena> arena;
    std::unique_ptr<BytecodeCompiler> compiler;
    std::unordered_map<std::string, TypeInfo> replVarTypes;
    auto resetRuntime = [&]() {
        arena = std::make_unique<ASTArena>();
        globalEnv = std::make_shared<Environment>();
        vm = std::make_shared<BytecodeVM>(globalEnv);
        vm->traceExecution = traceExecution;
        vm->debugMode = g_debugMode;
        compiler = std::make_unique<BytecodeCompiler>(*arena);
        compiler->checkModuleTypes = !g_disableTypeCheck;
        compiler->disableContracts = g_disableContracts;
        replVarTypes.clear();

        std::vector<std::string> builtinNames;
        for (const auto& pair : globalEnv->variables) builtinNames.push_back(pair.first);
        BytecodeCompiler::builtinNames.insert(builtinNames.begin(), builtinNames.end());
    };
    resetRuntime();

    std::string line;
    std::string multiline;
    ReplInputState inputState;
    std::vector<std::string> history;
    // Top-level REPL vars/functions compile to STORE_GLOBAL_SLOT, which never
    // touches globalEnv->variables (that map only holds pre-registered
    // builtins). Without also tracking each one's type here, the
    // typechecker's symbol table forgets every variable the moment the next
    // line is checked, so `x = 0` followed by `x == 1` reports "x used
    // before defined" even though the assignment already ran. This is kept
    // separate from `builtins` below (which declares everything as type
    // "Task") so a plain variable like `x` is typechecked as its real type
    // instead of as a callable.
    static const std::vector<std::string> replKeywords = {
        "task", "give", "out", "when", "other", "while", "repeat", "get",
        "in", "use", "export", "model", "struct", "enum", "try", "catch",
        "throw", "finally", "true", "false", "nil", "and", "or", "not",
        ":help", ":doc", ":quit", ":clear", ":reset", "help", "exit", "quit"
    };

    while (true) {
        const bool continuing = inputState.needsMoreInput();
        ReplReadResult readResult;
        if (interactive && ansi) {
            std::vector<std::string> candidates = replKeywords;
            for (const auto& item : replVarTypes) candidates.push_back(item.first);
            for (const auto& item : globalEnv->variables) candidates.push_back(item.first);
            std::string prompt = editPrompt(continuing, color);
            readResult = readInteractiveLine(prompt, history, candidates, ansi, line);
        } else {
            if (interactive) {
                std::cout << (continuing ? "... " : ">>> ") << std::flush;
            }
            readResult = std::getline(std::cin, line)
                ? ReplReadResult::Line : ReplReadResult::EndOfInput;
        }
        if (readResult == ReplReadResult::EndOfInput) {
            break;
        }
        if (readResult == ReplReadResult::Interrupted) {
            multiline.clear();
            inputState.reset();
            continue;
        }

        if (!continuing &&
            (line == ":quit" || line == "exit" || line == "quit")) {
            break;
        }

        if (!continuing && (line == ":help" || line == "help")) {
            std::cout << "EZ REPL commands:\n"
                         "  :help   Show this help\n"
                         "  :doc    Show docs (:doc <builtin>, :doc file.ez:task, or :doc --list)\n"
                         "  :clear  Clear the terminal screen\n"
                         "  :reset  Reset variables and runtime state\n"
                         "  :quit   Exit the REPL (also: exit, quit, Ctrl+D)\n"
                         "Use ez --help for command-line usage.\n";
            continue;
        }
        if (!continuing && line.rfind(":doc", 0) == 0 &&
            (line.size() == 4 || std::isspace(static_cast<unsigned char>(line[4])))) {
            std::string target = line.substr(4);
            while (!target.empty() && std::isspace(static_cast<unsigned char>(target.front()))) {
                target.erase(target.begin());
            }
            while (!target.empty() && std::isspace(static_cast<unsigned char>(target.back()))) {
                target.pop_back();
            }
            if (target.size() >= 2 &&
                ((target.front() == '"' && target.back() == '"') ||
                 (target.front() == '\'' && target.back() == '\''))) {
                target = target.substr(1, target.size() - 2);
            }
            if (target.empty()) {
                std::cout << "Usage: :doc <builtin> | :doc <file.ez>:<task> | :doc --list\n";
            } else if (target == "--list" || target == "-l") {
                showBuiltinDocList();
            } else {
                std::string error;
                if (!showDocTarget(target, error)) std::cout << error << '\n';
            }
            continue;
        }
        if (!continuing && line == ":clear") {
            if (interactive && ansi) std::cout << "\x1b[2J\x1b[H" << std::flush;
            else {
                std::cout << "Screen clearing requires an interactive terminal.\n";
            }
            continue;
        }
        if (!continuing && line == ":reset") {
            resetRuntime();
            std::cout << "REPL state reset.\n";
            continue;
        }
        if (interactive && !line.empty() &&
            (history.empty() || history.back() != line)) {
            history.push_back(line);
        }

        inputState.consume(line);
        multiline += line + "\n";

        if (inputState.needsMoreInput()) {
            continue;
        }
        
        // Process the input
        Lexer lexer(multiline, "repl");
        std::vector<Token> tokens = lexer.tokenize();
        
        if (!lexer.hasError()) {
            Parser parser(tokens, *arena);
            std::vector<StmtPtr> statements = parser.parse();
            
            if (!parser.hasError()) {
                std::vector<std::string> builtins;
                for (const auto& pair : globalEnv->variables) builtins.push_back(pair.first);
                
                bool typeCheckOk = true;
                std::unordered_map<std::string, TypeInfo> updatedTypes;
                if (!g_disableTypeCheck) {
                    TypeChecker typeChecker;
                    typeCheckOk = typeChecker.check(statements, builtins, replVarTypes);
                    // Snapshot now: `typeChecker` is scoped to this block, and we
                    // only want to keep this statement's types if it goes on to
                    // compile and execute cleanly below.
                    updatedTypes = typeChecker.declaredGlobals();
                }
                if (typeCheckOk) {
                    try {
                        CompileResult result = compiler->compile(statements);
                        if (result.success) {
                            // The compiler's global slot table is cumulative across
                            // REPL iterations (globalSlots persists on `compiler`),
                            // but the VM's backing storage (globalEnv->globalSlots)
                            // is only grown when we tell it to. growGlobalSlots()
                            // only fills in newly-added slots — unlike
                            // initGlobalSlots(), it never re-seeds a slot that
                            // already has a name, so a builtin the user has already
                            // reassigned (e.g. `readFile = ||{...}`) isn't clobbered
                            // back to the original builtin on the next line.
                            vm->growGlobalSlots(result.globalSlotNames);
                            vm->execute(result.mainFunction);
                            if (!g_disableTypeCheck) {
                                // declaredGlobals() includes the `builtins` entries
                                // too (declareVariable puts everything into the
                                // same table) — skip those here since `builtins`
                                // is already rebuilt fresh from globalEnv every
                                // line; only REPL-declared names need carrying
                                // forward.
                                std::unordered_set<std::string> builtinSet(builtins.begin(), builtins.end());
                                for (auto& [name, type] : updatedTypes) {
                                    if (!builtinSet.count(name)) replVarTypes[name] = type;
                                }
                            }
                        } else {
                            std::cerr << "Compile error: " << result.error << std::endl;
                        }
                    } catch (const std::exception& e) {
                        std::cerr << "Error: " << e.what() << std::endl;
                    }
                }
            }
        }
        multiline.clear();
        inputState.reset();
    }
    
    if (interactive) std::cout << "Goodbye!" << std::endl;
}
