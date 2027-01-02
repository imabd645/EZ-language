#ifndef TYPE_CHECKER_H
#define TYPE_CHECKER_H

#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <stdexcept>
#include "ast/AST.h"

struct TypeInfo {
    std::string baseType;
    std::vector<TypeInfo> typeArgs;
    
    TypeInfo() : baseType("Any") {}
    TypeInfo(const std::string& base) : baseType(base) {}
    TypeInfo(const std::string& base, std::vector<TypeInfo> args) : baseType(base), typeArgs(std::move(args)) {}
    
    static bool isNumericType(const std::string& t) {
        return t == "number" || t == "int" || t == "integer" || t == "float" || t == "double";
    }

    bool operator==(const TypeInfo& other) const {
        if (baseType == "Any" || other.baseType == "Any") return true;
        if ((baseType == "number" && isNumericType(other.baseType)) ||
            (other.baseType == "number" && isNumericType(baseType))) return true;
        if (baseType != other.baseType) return false;
        if (typeArgs.size() != other.typeArgs.size()) return false;
        for (size_t i = 0; i < typeArgs.size(); i++) {
            if (!(typeArgs[i] == other.typeArgs[i])) return false;
        }
        return true;
    }
    
    bool operator!=(const TypeInfo& other) const {
        return !(*this == other);
    }
    
    std::string toString() const {
        if (typeArgs.empty()) return baseType;
        std::string s = baseType + "[";
        for (size_t i = 0; i < typeArgs.size(); ++i) {
            s += typeArgs[i].toString();
            if (i + 1 < typeArgs.size()) s += ", ";
        }
        s += "]";
        return s;
    }
    
    static TypeInfo fromAST(const TypeASTPtr& ast) {
        if (!ast) return TypeInfo("Any");
        std::vector<TypeInfo> args;
        for (const auto& a : ast->typeArgs) args.push_back(fromAST(a));
        return TypeInfo(ast->baseType, args);
    }
};

struct FunctionSignature {
    std::vector<std::string> paramNames;
    std::vector<TypeInfo> paramTypes;
    TypeInfo returnType;
    bool isVariadic = false;
    size_t minArgs = 0;
    bool isAsync = false;
    std::shared_ptr<DeclarationMetadata> attributes;
    // When non-empty, each entry lists the parameter types of an accepted
    // fixed-arity overload (used for overloaded builtins like DateTime).
    std::vector<std::vector<TypeInfo>> overloads;
};

class TypeChecker {
public:
    TypeChecker();
    // `builtins` are declared as type "Task" (they're all callables) — this
    // is only correct for actual builtin functions. `knownGlobals` declares
    // each entry with its real, caller-supplied type instead; use it for
    // symbols whose type isn't "Task", e.g. a REPL replaying the type it
    // already inferred for a variable declared on an earlier line.
    bool check(const std::vector<StmtPtr>& statements,
               const std::vector<std::string>& builtins = {},
               const std::unordered_map<std::string, TypeInfo>& knownGlobals = {});

    // Top-level variable types as declared/inferred by the most recent
    // check(), keyed by name. Lets a caller that runs check() repeatedly on
    // the same growing program (the REPL) carry forward what each variable
    // actually is via knownGlobals above, instead of re-declaring it as
    // "Task" through `builtins`.
    const std::unordered_map<std::string, TypeInfo>& declaredGlobals() const;
    
private:
    struct Environment {
        std::unordered_map<std::string, TypeInfo> variables;
        std::unordered_map<std::string, FunctionSignature> functions;
        Environment* enclosing;
        
        Environment(Environment* enclosing = nullptr) : enclosing(enclosing) {}
    };
    
    Environment* currentEnv;
    // Snapshot of currentEnv->variables taken in check(), just before it
    // deletes currentEnv. declaredGlobals() serves this, since currentEnv
    // itself is never alive by the time a caller can ask for it.
    std::unordered_map<std::string, TypeInfo> lastCheckedGlobals;
    FunctionSignature* lastCheckedCallSig = nullptr;
    TypeInfo currentReturnType = TypeInfo("Any");
    std::string currentModel; // Tracks enclosing model for 'self'
    ExprPtr currentExprContext; // Tracks current expression for error reporting
    int loopDepth = 0;
    bool hadError = false;
    bool hasImports = false;
    std::unordered_map<std::string, std::string> modelHierarchy;
    std::unordered_map<std::string, std::vector<std::string>> genericParameters;
    // Every declared model name. modelHierarchy only holds models that have a
    // parent and genericParameters only generic ones, so neither can answer
    // "is this type a model?" -- which the operator-overloading rules need.
    std::unordered_set<std::string> declaredModels;

    // True if `t` names a user-defined model, whose instances may overload
    // operators (the VM looks the method up on the left-hand instance).
    bool isModelType(const TypeInfo& t) const {
        return declaredModels.count(t.baseType) > 0;
    }

    int currentDepth = 0;
    int tryDepth = 0;
    static constexpr int MAX_DEPTH = 100;

    struct DepthGuard {
        TypeChecker& checker;
        DepthGuard(TypeChecker& c, int line) : checker(c) {
            if (++checker.currentDepth > MAX_DEPTH) {
                checker.error(line, "Maximum nesting depth exceeded during type checking");
                throw std::runtime_error("Depth");
            }
        }
        ~DepthGuard() { --checker.currentDepth; }
    };

    void beginScope();
    void endScope();
    void declareVariable(const std::string& name, const TypeInfo& type);
    TypeInfo resolveVariable(const std::string& name);
    void registerBuiltinSignatures(const std::vector<std::string>& builtins);
    void checkOverloadedArgs(const ExprPtr& callee,
                             const std::string& name,
                             const FunctionSignature& sig,
                             const std::vector<ExprPtr>& args,
                             const std::vector<TypeInfo>& argTypes,
                             bool hasSpread);
    void declareFunction(const std::string& name, const FunctionSignature& sig);
    // Declares every direct-child task in `statements` (by signature, via
    // declareFunction) before any of their bodies are checked, so sibling
    // tasks can reference each other regardless of declaration order --
    // mirrors the top-level first pass in check() (see there), but for a
    // nested statement list (a block, or a task's own body) instead of the
    // whole program. Must be paired with the equivalent compiler-side fix
    // (BytecodeCompiler::predeclareLocalTasks) or code that typechecks
    // cleanly here would still crash at runtime with a nil self/mutual
    // call the compiler's own local-scope resolution can't see yet.
    void predeclareLocalTasks(const std::vector<StmtPtr>& statements);
    FunctionSignature* resolveFunction(const std::string& name);
    
    TypeInfo substituteType(const TypeInfo& type, const std::unordered_map<std::string, TypeInfo>& bindings);
    
    void error(const ExprPtr& expr, const std::string& message, const std::string& hint = "");
    void error(const StmtPtr& stmt, const std::string& message, const std::string& hint = "");
    void error(int line, int column, int length, const std::string& filename, const std::string& message, const std::string& hint = "");
    void error(int line, const std::string& message);

    void warn(const ExprPtr& expr, const std::string& message, const std::string& hint = "");
    void warn(const StmtPtr& stmt, const std::string& message, const std::string& hint = "");
    void warn(int line, int column, int length, const std::string& filename, const std::string& message, const std::string& hint = "");
    void warn(int line, const std::string& message);
    
    // Control Flow Analysis
    bool isTerminal(const StmtPtr& stmt) const;

    // Statements
    void checkStmt(const StmtPtr& stmt);
    void checkVarDecl(const VarDeclStmt& stmt);
    void checkTask(const TaskStmt& stmt);
    void checkGive(const GiveStmt& stmt);
    void checkBlock(const BlockStmt& stmt);
    void checkWhen(const WhenStmt& stmt);
    void checkWhile(const WhileStmt& stmt);
    void checkRepeat(const RepeatStmt& stmt);
    void checkGet(const GetStmt& stmt);
    void checkModel(const ModelStmt& stmt);
    void checkStruct(const StructStmt& stmt);
    void checkInterface(const InterfaceStmt& stmt);
    void checkTry(const TryStmt& stmt);
    void checkThrow(const ThrowStmt& stmt);
    void checkMatch(const MatchStmt& stmt);
    void checkStatic(const StaticStmt& stmt);
    
    // Expressions
    TypeInfo checkExpr(const ExprPtr& expr);
    TypeInfo checkAssign(const AssignExpr& expr);
    TypeInfo checkDestructureAssign(const DestructureAssignExpr& expr);
    TypeInfo checkBinary(const BinaryExpr& expr);
    TypeInfo checkUnary(const UnaryExpr& expr);
    TypeInfo checkCall(const CallExpr& expr);
    TypeInfo checkIdentifier(const IdentifierExpr& expr);
    TypeInfo checkLiteral(const LiteralExpr& expr);
    TypeInfo checkLambda(const LambdaExpr& expr);
    TypeInfo checkPropertyAccess(const PropertyAccessExpr& expr);
    TypeInfo checkSet(const SetExpr& expr);
    TypeInfo checkSelf(const SelfExpr& expr);
    TypeInfo checkSuper(const SuperExpr& expr);
    TypeInfo checkNew(const NewExpr& expr);
    TypeInfo checkIndex(const IndexExpr& expr);
    TypeInfo checkArray(const ArrayExpr& expr);
    TypeInfo checkTuple(const TupleExpr& expr);
    TypeInfo checkDictionary(const DictionaryExpr& expr);
    TypeInfo checkSpread(const SpreadExpr& expr);
    TypeInfo checkTernary(const TernaryExpr& expr);
    TypeInfo checkAwait(const AwaitExpr& expr);
};

#endif // TYPE_CHECKER_H
