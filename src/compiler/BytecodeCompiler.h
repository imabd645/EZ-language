#ifndef BYTECODE_COMPILER_H
#define BYTECODE_COMPILER_H

#include <vector>
#include <string>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <climits>
#include <cstdint>
#include "ast/AST.h"
#include "ast/ASTArena.h"
#include "bytecode/Bytecode.h"
#include "runtime/Value.h"

// Internal exception for unwinding compiler stack on errors
struct CompilerError : public std::runtime_error {
    CompilerError(const std::string& msg) : std::runtime_error(msg) {}
};

inline std::string getDirectoryName(const std::string& path) {
    size_t lastSlash = path.find_last_of("\\/");
    if (lastSlash == std::string::npos) return ".";
    return path.substr(0, lastSlash);
}


// ============================================================================
// Bytecode Compiler: AST -> Bytecode
// ============================================================================

class BytecodeCompiler {
public:
    BytecodeCompiler(ASTArena& arena);
    ASTArena& arena;
    
    // Configuration
    bool disableContracts = false;
    
    // Compile AST statements to bytecode
    CompileResult compile(const std::vector<StmtPtr>& statements);
    
    // Compile single function
    BytecodeFunctionPtr compileFunction(const TaskStmt& task, const std::string& name);
    
    // Virtual File System for packaged standalone executables
    static std::unordered_map<std::string, std::string> virtualFileSystem;

    // Names of the runtime builtins, so the compiler can warn when a bare
    // assignment would overwrite one.
    //
    // Assigning to a builtin replaces the function for the whole process:
    // `num = 0` inside any task makes every later num("12") fail with
    // "Value is not callable: integer", usually in unrelated code that never
    // touched the variable. The type checker already catches this in a script,
    // but imported modules are never type-checked -- and library code is
    // exactly where it does the most damage -- so the compiler warns too.
    //
    // Populated once at startup from the VM's global environment; empty in
    // contexts that never registered builtins, which simply disables the check.
    static std::unordered_set<std::string> builtinNames;
    static bool suppressWarnings;

    // `#ez-version` version requirements declared by modules pulled in via `use`.
    // The compiler checks each one against this interpreter as the module is
    // loaded; the list is kept so `ez --compile` can store the combined
    // requirement in the .ezc (a compiled program must not outlive the
    // constraints of the modules baked into it).
    static std::vector<std::string> moduleRequirements;

    // Seed existing global slot for eval() to prevent collisions
    void setGlobalSlot(const std::string& name, uint16_t slot);

private:
    int currentDepth = 0;
    static constexpr int MAX_DEPTH = 100;

    struct DepthGuard {
        BytecodeCompiler& compiler;
        DepthGuard(BytecodeCompiler& c, int line) : compiler(c) {
            if (++compiler.currentDepth > MAX_DEPTH) {
                compiler.currentLine = line;
                compiler.error("Maximum nesting depth exceeded during compilation");
            }
        }
        ~DepthGuard() { --compiler.currentDepth; }
    };

    // Current function being compiled
    struct Compiler {
        BytecodeFunctionPtr function;
        Compiler* enclosing;  // Parent compiler for nested functions
        
        // Local variables
        std::vector<Local> locals;
        size_t scopeDepth;
        
        // Upvalues
        std::vector<Upvalue> upvalues;
        
        // Label resolution for jumps
        std::unordered_map<std::string, size_t> labels;
        std::vector<std::pair<size_t, std::string>> pendingJumps;

        // Static variable name mangling
        std::unordered_map<std::string, std::string> statics;

        std::string currentClass;
        std::string currentParentClass;

        // try-with-finally blocks currently open in THIS function, innermost
        // last. `give` has to run each one's body before it returns, so it needs
        // to know which are pending -- see compileGive. Per-Compiler (rather
        // than global) because a `give` can never cross a function boundary.
        struct ActiveTry {
            StmtPtr body;     // the finally block to replay before returning
            int retvalSlot;   // hidden local that parks the return value meanwhile
            // Is a VM TryBlock for THIS statement on the tryStack at the point
            // currently being compiled? True in the try body, and in the catch
            // handlers when a finally exists (they get their own protected
            // region); false in catch handlers without a finally, because the VM
            // already consumed the handler when it unwound into the catch.
            // Leaving the region (give/escape/skip) must TRY_END exactly the live
            // ones -- an extra TRY_END pops an enclosing statement's handler.
            bool handlerLive = true;
        };
        std::vector<ActiveTry> ActiveTrys;

        size_t maxLocals;
        int compilerId;
        
        bool isHarvesting;  // Force top-level assignments to be locals (for modules)
        bool isCached = false;

        Compiler(const std::string& name, size_t arity, Compiler* parent = nullptr);
    };
    
    Compiler* current;
    std::vector<BytecodeFunctionPtr> compiledFunctions;
    
    // Compilation state
    size_t currentLine;
    std::string currentFile;
    // Directory of the top-level script (empty when not known). Used so an
    // app's own <app_dir>/lib is searched before the global interpreter lib
    // even when the interpreter is launched from a different working dir.
    std::string entryFileDir;
    bool hadError;
    std::string errorMessage;
    
    // Global slot table: name -> slot index (Issue C optimization)
    std::unordered_map<std::string, uint16_t> globalSlots;
    // Widened beyond uint16_t so the overflow check in globalSlotFor() can
    // actually observe a value above 65535 before it would wrap; keeping this
    // as uint16_t made `nextGlobalSlot > 65535` always false (caught by
    // -Wtype-limits) and let a 65536th global silently alias slot 0 instead
    // of reporting "Too many global variables".
    uint32_t nextGlobalSlot = 0;
    
    // Current function's contract clauses (threaded from compileFunction → compileGive)
    const std::vector<std::pair<ExprPtr, std::string>>* currentEnsuresClauses = nullptr;
    // Map from old()-expr string key → local slot holding the captured entry value
    std::unordered_map<std::string, size_t> oldCaptures;

    // Allocate or look up a global slot index for a given name.
    // Idempotent: repeated calls for the same name return the same slot.
    
    // Module resolution caches
    std::unordered_set<std::string> compilingModules;
    // Builtins already warned about, so one mistake is reported once rather
    // than once per assignment.
    std::unordered_set<std::string> warnedBuiltins;
    std::unordered_map<std::string, std::vector<StmtPtr>> astCache;
    std::unordered_set<std::string> declaredTypes;
    void scanDeclaredTypes(const std::vector<StmtPtr>& stmts);
    bool isTypeMatchPattern(const std::string& name) const;

    uint16_t globalSlotFor(const std::string& name);
    
    // === Expression Compilation ===
    void compileExpr(const ExprPtr& expr);
    void compileLiteral(const LiteralExpr& expr);
    void compileIdentifier(const IdentifierExpr& expr);
    void compileBinary(const BinaryExpr& expr);
    void compileUnary(const UnaryExpr& expr);
    void compileCall(const CallExpr& expr, bool isTailCall = false);
    void compileIndex(const IndexExpr& expr);

    // How the source spelled a callee, and the table the VM reads it from when
    // a call fails. Without this the runtime can only report the value's type,
    // and "nil is not callable" on a line with three calls names none of them.
    std::string calleeDisplayName(const ExprPtr& callee);
    void recordCallSite(const std::string& name);

    // The ModuleNotFoundError text: what was asked for, everywhere the compiler
    // looked, and the nearest installed names.
    std::string moduleNotFound(const std::string& path,
                               const std::vector<std::string>& searched,
                               const std::string& directoryHit);
    void compileArray(const ArrayExpr& expr);
    void compileAssign(const AssignExpr& expr);
    bool compileCompoundAssignFast(const AssignExpr& expr);
    void compileDestructureAssign(const DestructureAssignExpr& expr);
    void compileLogical(const LogicalExpr& expr);
    void compileLogicalShortCircuit(const BinaryExpr& expr);
    void compileTernary(const TernaryExpr& expr);
    void compileLambda(const LambdaExpr& expr);
    void compilePropertyAccess(const PropertyAccessExpr& expr);
    void compileSelf(const SelfExpr& expr);
    void compileSuper(const SuperExpr& expr);
    void compileNew(const NewExpr& expr);
    void compileTuple(const TupleExpr& expr);
    void compileSet(const SetExpr& expr);
    void compileDictionary(const DictionaryExpr& expr);
    void compileSpread(const SpreadExpr& expr);
    void compileAwait(const AwaitExpr& expr);
    
    // === Statement Compilation ===
    void compileStmt(const StmtPtr& stmt);
    void compileExpressionStmt(const ExpressionStmt& stmt);
    void compileOutStmt(const OutStmt& stmt);
    void compileVarDecl(const VarDeclStmt& stmt);
    void compileBlock(const BlockStmt& stmt);
    // Reserves a local slot for every direct-child task declaration in
    // `statements` before any of their bodies are compiled, so sibling
    // tasks can call each other regardless of declaration order (mutual
    // recursion) and each can call itself (self-recursion). Shared by
    // compileBlock(), compileFunction()'s task-body loop, and the existing
    // module-body pass (see compileUse's TaskStmt pre-pass) that this
    // mirrors. Safe to call on a list with no tasks in it (no-op).
    void predeclareLocalTasks(const std::vector<StmtPtr>& statements);
    void compileWhen(const WhenStmt& stmt);
    void compileWhile(const WhileStmt& stmt);
    void compileRepeat(const RepeatStmt& stmt);
    void compileGet(const GetStmt& stmt);
    void compileMatch(const MatchStmt& stmt);
    void compileTask(const TaskStmt& stmt);
    void compileGive(const GiveStmt& stmt);
    void compileContractChecks(const std::vector<std::pair<ExprPtr, std::string>>& clauses, bool isPrecondition);
    void compileUse(const UseStmt& stmt);
    void compileEscape(const EscapeStmt& stmt);
    void compileSkip(const SkipStmt& stmt);
    void compileModel(const ModelStmt& stmt);
    void compileInterface(const InterfaceStmt& stmt);
    void compileStatic(const StaticStmt& stmt);
    void compileTry(const TryStmt& stmt);
    void compileThrow(const ThrowStmt& stmt);
    void compileExport(const ExportStmt& stmt);
    
    // === Scope Management ===
    void beginScope();
    void endScope();
    size_t addLocal(const std::string& name, bool isConst = false);
    int resolveLocal(const std::string& name);
    int resolveUpvalue(const std::string& name);
    int addUpvalue(size_t index, Upvalue::Type type);
    std::string resolveStatic(const std::string& name);
    void markInitialized();
    bool inModuleScope() const;
    std::string suggestIdentifier(const std::string& name) const;
    
    // === Code Emission ===
    Chunk& currentChunk() { return current->function->chunk; }
    void emitByte(uint8_t byte);
    void emitBytes(uint8_t b1, uint8_t b2);
    void emitOp(OpCode op);
    void emitConstant(const Constant& constant);
    void emitConstant(const Value& value);
    // Local access that picks the narrow or wide opcode by slot number, so no
    // call site has to remember the 256-slot boundary. Everything that touches a
    // local goes through these.
    void emitLoadLocal(size_t slot);
    void emitStoreLocal(size_t slot);

    size_t emitJump(OpCode jumpOp);
    void patchJump(size_t offset);
    void emitLoop(size_t loopStart);
    void emitReturn();
    void emitClosure(const TaskStmt& stmt, bool isMethod = false);
    
    // === Helpers ===
    size_t makeConstant(const Constant& constant);
    size_t identifierConstant(const std::string& name);
    void error(const std::string& message);
    void errorAt(const std::string& message, int line);
    void warnBuiltinAssignment(const std::string& name, size_t line);
    void emitLoadSelf();
    
    // === Optimizations ===
      // Convert JUMP_IF_FALSE + JUMP to single op
    
    bool isConstant(const ExprPtr& expr, Constant& out);
    static bool isConstantTruthy(const Constant& c);
    static std::string constantToString(const Constant& c);
    static bool constantEquals(const Constant& a, const Constant& b);
    
    // === Loop Handling ===
    struct LoopContext {
        size_t start;           // Bytecode offset of loop start
        std::vector<size_t> breaks;    // Jump offsets to patch
        std::vector<size_t> continues; // Loop offsets to patch
        size_t tryDepth;    // ActiveTrys.size() when loop started
        int scopeDepth;         // scope depth when loop started
    };
    std::vector<LoopContext> loopStack;
    void startLoop();
    void endLoop();
    void emitBreak();
    void emitContinue();
    
    // === Try-Catch ===
    struct TryContext {
        size_t tryStart;
        size_t catchJump;
        std::vector<std::string> catchVars;
    };
    std::vector<TryContext> tryStack;
};

#endif // BYTECODE_COMPILER_H
