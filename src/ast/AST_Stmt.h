#ifndef AST_STMT_H
#define AST_STMT_H

#include "AST_Core.h"
#include "AST_Expr.h"
#include "ASTArena.h"
#include "runtime/DeclarationMetadata.h"

// Block of statements

struct ExpressionStmt {
    ExprPtr expr;
    explicit ExpressionStmt(ExprPtr expr) : expr(std::move(expr)) {}
};

struct OutStmt {
    ExprPtr expr;
    explicit OutStmt(ExprPtr expr) : expr(std::move(expr)) {}
};

struct VarDeclStmt {
    std::string name;
    ExprPtr initializer;
    TypeASTPtr typeHint;
    VarDeclStmt(std::string name, ExprPtr initializer, TypeASTPtr typeHint = nullptr)
        : name(std::move(name)), initializer(std::move(initializer)), typeHint(std::move(typeHint)) {}
};

struct BlockStmt {
    std::vector<StmtPtr> statements;
    
    explicit BlockStmt(std::vector<StmtPtr> stmts) : statements(std::move(stmts)) {}
};

// If statement (when/other)
struct WhenStmt {
    ExprPtr condition;
    StmtPtr thenBranch;
    StmtPtr elseBranch; // May be nullptr
    
    WhenStmt(ExprPtr cond, StmtPtr thenBr, StmtPtr elseBr = nullptr)
        : condition(std::move(cond)), thenBranch(std::move(thenBr)), elseBranch(std::move(elseBr)) {}
};

// While loop
struct WhileStmt {
    ExprPtr condition;
    StmtPtr body;
    
    WhileStmt(ExprPtr cond, StmtPtr body)
        : condition(std::move(cond)), body(std::move(body)) {}
};

// Repeat loop (for loop)
struct RepeatStmt {
    std::string variable;
    ExprPtr start;
    ExprPtr end;
    ExprPtr step;
    StmtPtr body;
    
    RepeatStmt(const std::string& var, ExprPtr s, ExprPtr e, ExprPtr st, StmtPtr b)
        : variable(var), start(std::move(s)), end(std::move(e)), step(std::move(st)), body(std::move(b)) {}
};

// Foreach loop (get x in array or get [k,v] in dict)
struct GetStmt {
    std::string variable;
    std::string valueVariable; // Optional second variable for dict KV iteration
    ExprPtr iterable;
    StmtPtr body;
    
    GetStmt(const std::string& var, const std::string& valVar, ExprPtr iter, StmtPtr body)
        : variable(var), valueVariable(valVar), iterable(std::move(iter)), body(std::move(body)) {}
};

struct MatchArm {
    ExprPtr pattern; // nullptr indicates the 'other' (default) arm
    StmtPtr body;
};

// Match statement (match x { 1 => ... other => ... })
struct MatchStmt {
    ExprPtr subject;
    std::vector<MatchArm> arms;
    
    MatchStmt(ExprPtr subject, std::vector<MatchArm> arms)
        : subject(std::move(subject)), arms(std::move(arms)) {}
};


// Function definition (task)
// Rate-limit configuration for @ratelimit decorator
struct RateLimitConfig {
    int         count;    // max calls per window
    std::string per;      // "second","minute","hour","day"
    ExprPtr     keyExpr;  // nullptr = "global"
};

struct TaskStmt {
    std::string name;
    std::vector<std::string> params;
    std::vector<TypeASTPtr> paramTypes;
    std::vector<ExprPtr> defaultValues; // nullptr = required, ExprPtr = default value
    TypeASTPtr returnType;
    std::vector<StmtPtr> body;
    bool isVariadic = false;
    bool isAsync = false;
    // Design-by-Contract clauses
    std::vector<std::pair<ExprPtr, std::string>> requiresClauses; // {condition, message}
    std::vector<std::pair<ExprPtr, std::string>> ensuresClauses;  // {condition, message}
    // old() captures: {hidden_var_name, expr_to_capture}
    std::vector<std::pair<std::string, ExprPtr>> oldCaptures;
    // Decorator flags
    bool isCached = false;
    RateLimitConfig* rateLimit = nullptr; // nullptr = not rate limited
    std::vector<ExprPtr> userDecorators; // Custom user-defined decorators
    std::shared_ptr<DeclarationMetadata> attributes;
    std::vector<std::string> typeParams;
    
    TaskStmt(const std::string& name, std::vector<std::string> params, std::vector<TypeASTPtr> paramTypes,
             std::vector<ExprPtr> defaultValues, TypeASTPtr returnType, std::vector<StmtPtr> body, bool variadic = false, bool isAsync = false)
        : name(name), params(std::move(params)), paramTypes(std::move(paramTypes)), defaultValues(std::move(defaultValues)),
          returnType(std::move(returnType)), body(std::move(body)), isVariadic(variadic), isAsync(isAsync) {}
};

// Return statement (give)
struct GiveStmt {
    ExprPtr value; // May be nullptr for bare 'give'
    
    explicit GiveStmt(ExprPtr val = nullptr) : value(std::move(val)) {}
};

// Break statement (escape)
struct EscapeStmt {};

// Continue statement (skip)
struct SkipStmt {};

// Member visibility
enum class MemberVisibility {
    PUBLIC,   // shown
    PRIVATE   // hidden
};

// Validate rule for @validate decorator on model fields
struct ValidateRule {
    std::string ruleName;  // "minlen","maxlen","min","max","email","pattern","notnull"
    ExprPtr     param;     // nullptr for rules without params
    std::string message;   // custom message or auto-generated
};

// Model member (property or method)
struct ModelMember {
    MemberVisibility visibility;
    bool isStatic = false;
    bool isMethod;
    bool isAsync = false;
    bool isCached = false;   // @cached decorator on methods
    bool isVariadic = false; // Variadic method (...args)
    std::string name;
    std::vector<std::string> typeParams; // For generic methods
    TypeASTPtr typeHint; // For properties and methods (return type)
    ExprPtr initializer;  // For properties
    std::vector<std::string> params;  // For methods
    std::vector<TypeASTPtr> paramTypes; // For methods
    std::vector<ExprPtr> defaultValues; // For methods
    std::vector<StmtPtr> body;  // For methods
    std::vector<ValidateRule> validators; // @validate rules (for properties)
    // Design-by-Contract clauses for methods -- see TaskStmt's fields of the
    // same name. The model-member parser previously never checked for
    // REQUIRES/ENSURES tokens after a method signature at all (only the
    // top-level task parser did), so `task foo(x) requires x > 0 { ... }`
    // inside a model failed to parse even though the error message
    // (describeMisplacedKeyword) implied it should work "directly after the
    // task signature" -- it just never actually worked for methods.
    std::vector<std::pair<ExprPtr, std::string>> requiresClauses;
    std::vector<std::pair<ExprPtr, std::string>> ensuresClauses;
    // Custom user-defined decorators on a method (e.g. a hand-written
    // `@logged` above `task foo(...) { ... }` inside a model body). Only
    // `@cached` used to be recognized here at all -- any other decorator,
    // built-in or user-defined, hit a parse error the moment it appeared
    // above a method, even though top-level tasks support arbitrary
    // decorators via the exact same `userDecorators` mechanism (see
    // TaskStmt's field of the same name).
    std::vector<ExprPtr> userDecorators;
    std::shared_ptr<DeclarationMetadata> attributes;
};

// Static variable declaration (persistent across task calls)
struct StaticStmt {
    std::string name;
    ExprPtr initializer;
    
    StaticStmt(const std::string& name, ExprPtr init)
        : name(name), initializer(std::move(init)) {}
};

struct InterfaceMethod {
    std::string name;
    std::vector<std::string> params;
    std::vector<TypeASTPtr> paramTypes;
    TypeASTPtr returnType;
};

// Interface definition
struct InterfaceStmt {
    int line;
    std::string name;
    std::vector<InterfaceMethod> methods;
    std::vector<std::string> typeParams;
    
    InterfaceStmt(int line, const std::string& name, std::vector<InterfaceMethod> methods)
        : line(line), name(name), methods(std::move(methods)) {}
};

// Model (class) definition
struct ModelStmt {
    int line;
    std::string name;
    std::string parentName;  // For inheritance (empty if none)
    std::vector<std::string> interfaces; // For implements
    std::vector<std::string> initParams;
    std::vector<TypeASTPtr> initParamTypes;
    std::vector<ExprPtr> initDefaultValues;
    std::vector<StmtPtr> initBody;
    bool hasInit = false;
    std::vector<ModelMember> members;
    // Decorator fields
    bool audited  = false;     // @audited
    bool snapshot = false;     // @snapshot
    std::vector<ExprPtr> userDecorators; // Custom user-defined decorators
    std::vector<std::string> typeParams;
        
    ModelStmt(int line, const std::string& name, const std::string& parent,
              std::vector<std::string> interfaces,
              std::vector<std::string> initParams, 
              std::vector<TypeASTPtr> initParamTypes,
              std::vector<ExprPtr> initDefaultValues,
              std::vector<StmtPtr> initBody,
              std::vector<ModelMember> members,
              bool hasInit = false)
        : line(line), name(name), parentName(parent), interfaces(std::move(interfaces)),
          initParams(std::move(initParams)), initParamTypes(std::move(initParamTypes)), initDefaultValues(std::move(initDefaultValues)),
          initBody(std::move(initBody)), members(std::move(members)), hasInit(hasInit) {}
};

// Struct definition (simplified class)
struct StructStmt {
    std::string name;
    std::vector<std::string> fields;
    std::vector<TypeASTPtr> types;
    std::vector<ExprPtr> defaults;
    std::vector<std::string> typeParams;
    
    StructStmt(const std::string& name, std::vector<std::string> fields, std::vector<TypeASTPtr> types, std::vector<ExprPtr> defaults)
        : name(name), fields(std::move(fields)), types(std::move(types)), defaults(std::move(defaults)) {}
};

// Use statement (import)
struct UseStmt {
    std::string path;
    std::string alias;
    std::vector<std::pair<std::string, std::string>> imports;
    
    UseStmt(const std::string& path, const std::string& alias = "",
            std::vector<std::pair<std::string, std::string>> imports = {})
        : path(path), alias(alias), imports(std::move(imports)) {}
};

struct CatchBlock {
    std::string typeName; // Optional (e.g., catch MyError e)
    std::string varName;
    StmtPtr body;
};

// Try-Catch-Finally statement
struct TryStmt {
    StmtPtr tryBlock;
    std::vector<CatchBlock> catchBlocks;
    StmtPtr finallyBlock; // Optional finally block
    
    TryStmt(StmtPtr tryBlk, std::vector<CatchBlock> catchBlocks, StmtPtr finallyBlk = nullptr)
        : tryBlock(std::move(tryBlk)), catchBlocks(std::move(catchBlocks)), finallyBlock(std::move(finallyBlk)) {}
};

// Throw statement (error)
struct ThrowStmt {
    ExprPtr expr;
    
    explicit ThrowStmt(ExprPtr expr) : expr(std::move(expr)) {}
};

// Export statement  marks a declaration as publicly visible in namespaced module imports
struct ExportStmt {
    StmtPtr inner;  // The wrapped task/variable/model declaration
    std::vector<std::pair<std::string, std::string>> names;

    explicit ExportStmt(StmtPtr inner) : inner(std::move(inner)) {}
    explicit ExportStmt(std::vector<std::pair<std::string, std::string>> names)
        : inner(nullptr), names(std::move(names)) {}
};

// Helper functions to create expressions
inline ExprPtr makeLiteralExpr(ASTArena& arena, int line, int column, int length, const std::string& file, std::nullptr_t) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<LiteralExpr>(nullptr));
}

inline ExprPtr makeLiteralExpr(ASTArena& arena, int line, int column, int length, const std::string& file, double val) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<LiteralExpr>(val));
}

inline ExprPtr makeLiteralExpr(ASTArena& arena, int line, int column, int length, const std::string& file, long long val) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<LiteralExpr>(val));
}

inline ExprPtr makeLiteralExpr(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& val) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<LiteralExpr>(val));
}

inline ExprPtr makeLiteralExpr(ASTArena& arena, int line, int column, int length, const std::string& file, bool val) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<LiteralExpr>(val));
}

inline ExprPtr makeIdentifierExpr(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& name) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<IdentifierExpr>(name));
}

inline ExprPtr makeBinaryExpr(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr left, TokenType op, ExprPtr right) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<BinaryExpr>(std::move(left), op, std::move(right)));
}

inline ExprPtr makeUnaryExpr(ASTArena& arena, int line, int column, int length, const std::string& file, TokenType op, ExprPtr operand) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<UnaryExpr>(op, std::move(operand)));
}

inline ExprPtr makeCallExpr(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr callee, std::vector<ExprPtr> args, std::vector<std::string> argNames = {}) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<CallExpr>(std::move(callee), std::move(args), std::move(argNames)));
}

inline ExprPtr makeIndexExpr(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr object, ExprPtr index) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<IndexExpr>(std::move(object), std::move(index)));
}

inline ExprPtr makeArrayExpr(ASTArena& arena, int line, int column, int length, const std::string& file, std::vector<ExprPtr> elements) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<ArrayExpr>(std::move(elements)));
}

inline ExprPtr makeTupleExpr(ASTArena& arena, int line, int column, int length, const std::string& file, std::vector<ExprPtr> elements) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<TupleExpr>(std::move(elements)));
}

inline ExprPtr makeAssignExpr(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& name, ExprPtr value, ExprPtr index = nullptr, ExprPtr object = nullptr, std::optional<TokenType> compoundOp = std::nullopt) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<AssignExpr>(name, std::move(value), std::move(index), std::move(object), compoundOp));
}

inline ExprPtr makeDestructureAssignExpr(ASTArena& arena, int line, int column, int length, const std::string& file, std::vector<ExprPtr> targets, ExprPtr value) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<DestructureAssignExpr>(std::move(targets), std::move(value)));
}

inline ExprPtr makeLogicalExpr(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr left, TokenType op, ExprPtr right) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<LogicalExpr>(std::move(left), op, std::move(right)));
}

inline ExprPtr makeLambdaExpr(ASTArena& arena, int line, int column, int length, const std::string& file, std::vector<std::string> params, std::vector<TypeASTPtr> paramTypes, ExprPtr body, TypeASTPtr returnType = nullptr, bool variadic = false, bool isAsync = false) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<LambdaExpr>(std::move(params), std::move(paramTypes), std::move(body), std::move(returnType), variadic, isAsync));
}

inline ExprPtr makeLambdaExpr(ASTArena& arena, int line, int column, int length, const std::string& file, std::vector<std::string> params, std::vector<TypeASTPtr> paramTypes, std::vector<StmtPtr> stmtBody, TypeASTPtr returnType = nullptr, bool variadic = false, bool isAsync = false) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<LambdaExpr>(std::move(params), std::move(paramTypes), std::move(stmtBody), std::move(returnType), variadic, isAsync));
}

// Helper functions to create statements
inline StmtPtr makeExpressionStmt(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr expr) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<ExpressionStmt>(std::move(expr)));
}

inline StmtPtr makeOutStmt(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr expr) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<OutStmt>(std::move(expr)));
}

inline StmtPtr makeVarDeclStmt(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& name, ExprPtr init, TypeASTPtr typeHint = nullptr) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<VarDeclStmt>(name, std::move(init), std::move(typeHint)));
}

inline StmtPtr makeBlockStmt(ASTArena& arena, int line, int column, int length, const std::string& file, std::vector<StmtPtr> stmts) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<BlockStmt>(std::move(stmts)));
}

inline StmtPtr makeWhenStmt(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr cond, StmtPtr thenBr, StmtPtr elseBr = nullptr) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<WhenStmt>(std::move(cond), std::move(thenBr), std::move(elseBr)));
}

inline StmtPtr makeWhileStmt(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr cond, StmtPtr body) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<WhileStmt>(std::move(cond), std::move(body)));
}

inline StmtPtr makeRepeatStmt(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& var, ExprPtr start, ExprPtr end, ExprPtr step, StmtPtr body) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<RepeatStmt>(var, std::move(start), std::move(end), std::move(step), std::move(body)));
}

inline StmtPtr makeGetStmt(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& var, ExprPtr iter, StmtPtr body) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<GetStmt>(var, "", std::move(iter), std::move(body)));
}

inline StmtPtr makeGetKVStmt(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& keyVar, const std::string& valVar, ExprPtr iter, StmtPtr body) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<GetStmt>(keyVar, valVar, std::move(iter), std::move(body)));
}

inline StmtPtr makeMatchStmt(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr subject, std::vector<MatchArm> arms) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<MatchStmt>(std::move(subject), std::move(arms)));
}

inline StmtPtr makeTaskStmt(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& name, std::vector<std::string> params, std::vector<TypeASTPtr> paramTypes,
                            std::vector<ExprPtr> defaultValues, TypeASTPtr returnType, std::vector<StmtPtr> body, bool variadic = false, bool isAsync = false) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<TaskStmt>(name, std::move(params), std::move(paramTypes),
                                                                     std::move(defaultValues), std::move(returnType), std::move(body), variadic, isAsync));
}

inline StmtPtr makeGiveStmt(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr val = nullptr) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<GiveStmt>(std::move(val)));
}

inline StmtPtr makeEscapeStmt(ASTArena& arena, int line, int column, int length, const std::string& file) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<EscapeStmt>());
}

inline StmtPtr makeSkipStmt(ASTArena& arena, int line, int column, int length, const std::string& file) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<SkipStmt>());
}

inline ExprPtr makePropertyAccessExpr(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr obj, const std::string& prop, bool isOptional = false) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<PropertyAccessExpr>(std::move(obj), prop, isOptional));
}

inline ExprPtr makeSelfExpr(ASTArena& arena, int line, int column, int length, const std::string& file) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<SelfExpr>());
}

inline ExprPtr makeSuperExpr(ASTArena& arena, int line, int column, int length, const std::string& file) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<SuperExpr>());
}

inline ExprPtr makeNewExpr(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& className, std::vector<ExprPtr> args, std::vector<TypeASTPtr> typeArgs = {}) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<NewExpr>(className, std::move(args), std::move(typeArgs)));
}

inline ExprPtr makeSetExpr(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr object, const std::string& name, ExprPtr value, std::optional<TokenType> compoundOp = std::nullopt) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<SetExpr>(std::move(object), name, std::move(value), compoundOp));
}

inline ExprPtr makeDictionaryExpr(ASTArena& arena, int line, int column, int length, const std::string& file, std::vector<std::pair<ExprPtr, ExprPtr>> pairs) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<DictionaryExpr>(std::move(pairs)));
}

inline ExprPtr makeSpreadExpr(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr expr) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<SpreadExpr>(std::move(expr)));
}

inline ExprPtr makeTernaryExpr(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr cond, ExprPtr thenBr, ExprPtr elseBr) {
    return arena.allocate<Expr>(line, column, length, file, arena.allocate<TernaryExpr>(std::move(cond), std::move(thenBr), std::move(elseBr)));
}

inline StmtPtr makeInterfaceStmt(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& name, std::vector<InterfaceMethod> methods) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<InterfaceStmt>(line, name, std::move(methods)));
}

inline StmtPtr makeModelStmt(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& name, const std::string& parent,
                             std::vector<std::string> interfaces,
                             std::vector<std::string> initParams, 
                             std::vector<TypeASTPtr> initParamTypes,
                             std::vector<ExprPtr> initDefaultValues,
                             std::vector<StmtPtr> initBody,
                             std::vector<ModelMember> members,
                             bool hasInit = false) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<ModelStmt>(
        line, name, parent, std::move(interfaces), std::move(initParams), std::move(initParamTypes),
        std::move(initDefaultValues), std::move(initBody), std::move(members), hasInit));
}

inline StmtPtr makeStructStmt(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& name, std::vector<std::string> fields, std::vector<TypeASTPtr> types, std::vector<ExprPtr> defaults) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<StructStmt>(name, std::move(fields), std::move(types), std::move(defaults)));
}

inline StmtPtr makeUseStmt(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& path, const std::string& alias = "", std::vector<std::pair<std::string, std::string>> imports = {}) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<UseStmt>(path, alias, std::move(imports)));
}

inline StmtPtr makeTryStmt(ASTArena& arena, int line, int column, int length, const std::string& file, StmtPtr tryBlk, std::vector<CatchBlock> catchBlocks, StmtPtr finallyBlk = nullptr) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<TryStmt>(std::move(tryBlk), std::move(catchBlocks), std::move(finallyBlk)));
}

inline StmtPtr makeThrowStmt(ASTArena& arena, int line, int column, int length, const std::string& file, ExprPtr expr) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<ThrowStmt>(std::move(expr)));
}

inline StmtPtr makeStaticStmt(ASTArena& arena, int line, int column, int length, const std::string& file, const std::string& name, ExprPtr init) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<StaticStmt>(name, std::move(init)));
}

inline StmtPtr makeExportStmt(ASTArena& arena, int line, int column, int length, const std::string& file, StmtPtr inner) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<ExportStmt>(std::move(inner)));
}

inline StmtPtr makeExportListStmt(ASTArena& arena, int line, int column, int length, const std::string& file, std::vector<std::pair<std::string, std::string>> names) {
    return arena.allocate<Stmt>(line, column, length, file, arena.allocate<ExportStmt>(std::move(names)));
}


#endif // AST_STMT_H
