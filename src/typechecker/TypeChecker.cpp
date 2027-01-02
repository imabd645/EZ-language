#include "typechecker/TypeChecker.h"
#include "compiler/BytecodeCompiler.h"
#include <iostream>
#include <fstream>
#include <functional>
#include <algorithm>

// Fix 2.3: Use the VM's in-memory source registry instead of re-opening files on every diagnostic
// This function is defined in BytecodeVM.cpp and populated by the Lexer via EZ_RegisterSource()
extern const std::string* EZ_GetSourceLine(const std::string& filename, int line);


TypeChecker::TypeChecker() : currentEnv(nullptr), currentReturnType("Any"), hadError(false) {}

const std::unordered_map<std::string, TypeInfo>& TypeChecker::declaredGlobals() const {
    // check() deletes currentEnv (and nulls it) before returning, so this
    // reads the snapshot check() takes right before that delete — not
    // currentEnv itself, which is never valid by the time a caller gets to
    // call this. (Previously it read currentEnv here, so every call after a
    // completed check() silently returned empty — the REPL's "carry a
    // variable's type to the next line" fix never actually carried anything.)
    return lastCheckedGlobals;
}

void TypeChecker::error(const ExprPtr& expr, const std::string& message, const std::string& hint) {
    if (expr) error(expr->line, expr->column, expr->length, expr->filename, message, hint);
    else error(0, 0, 0, "", message, hint);
}

void TypeChecker::error(const StmtPtr& stmt, const std::string& message, const std::string& hint) {
    if (stmt) error(stmt->line, stmt->column, stmt->length, stmt->filename, message, hint);
    else error(0, 0, 0, "", message, hint);
}

void TypeChecker::error(int line, int column, int length, const std::string& filename, const std::string& message, const std::string& hint) {
    hadError = true;
    std::cerr << "\033[31mType Error\033[0m at line " << line << ", column " << column << ":\n\n";

    // Fix 2.3: use in-memory source registry (populated by Lexer) instead of re-opening the file
    if (!filename.empty() && line > 0) {
        const std::string* srcLine = EZ_GetSourceLine(filename, line);
        if (srcLine && !srcLine->empty()) {
            std::cerr << "  " << *srcLine << "\n";
            if (column > 0) {
                std::cerr << "  " << std::string(column - 1, ' ');
                int caretLen = length > 0 ? length : 1;
                std::cerr << std::string(caretLen, '^') << "\n";
            }
        }
    }

    std::cerr << "  " << message << "\n";
    if (!hint.empty()) {
        std::cerr << "\n  Hint: " << hint << "\n";
    }
    std::cerr << "\n";
}

void TypeChecker::error(int line, const std::string& message) {
    error(line, 1, 1, "", message, "");
}

void TypeChecker::warn(const ExprPtr& expr, const std::string& message, const std::string& hint) {
    if (expr) warn(expr->line, expr->column, expr->length, expr->filename, message, hint);
    else warn(0, 0, 0, "", message, hint);
}

void TypeChecker::warn(const StmtPtr& stmt, const std::string& message, const std::string& hint) {
    if (stmt) warn(stmt->line, stmt->column, stmt->length, stmt->filename, message, hint);
    else warn(0, 0, 0, "", message, hint);
}

void TypeChecker::warn(int line, int column, int length, const std::string& filename, const std::string& message, const std::string& hint) {
    if (BytecodeCompiler::suppressWarnings) return;
    std::cerr << "\033[33mType Warning\033[0m at line " << line << ", column " << column << ":\n\n";

    // Fix 2.3: use in-memory source registry instead of re-opening the file per warning
    if (!filename.empty() && line > 0) {
        const std::string* srcLine = EZ_GetSourceLine(filename, line);
        if (srcLine && !srcLine->empty()) {
            std::cerr << "  " << *srcLine << "\n";
            if (column > 0) {
                std::cerr << "  " << std::string(column - 1, ' ');
                int caretLen = length > 0 ? length : 1;
                std::cerr << std::string(caretLen, '^') << "\n";
            }
        }
    }

    std::cerr << "  " << message << "\n";
    if (!hint.empty()) {
        std::cerr << "\n  Hint: " << hint << "\n";
    }
    std::cerr << "\n";
}

void TypeChecker::warn(int line, const std::string& message) {
    warn(line, 0, 0, "", message, "");
}

TypeInfo TypeChecker::substituteType(const TypeInfo& type, const std::unordered_map<std::string, TypeInfo>& bindings) {
    if (bindings.count(type.baseType)) {
        TypeInfo res = bindings.at(type.baseType);
        // If the original type also had type args, we might need to preserve them or substitute them.
        // For standard generics, `T` won't have type args. 
        return res;
    }
    
    TypeInfo result = type;
    for (size_t i = 0; i < result.typeArgs.size(); i++) {
        result.typeArgs[i] = substituteType(result.typeArgs[i], bindings);
    }
    return result;
}

void TypeChecker::beginScope() {
    currentEnv = new Environment(currentEnv);
}

void TypeChecker::endScope() {
    Environment* old = currentEnv;
    currentEnv = currentEnv->enclosing;
    delete old;
}

void TypeChecker::declareVariable(const std::string& name, const TypeInfo& type) {
    if (currentEnv) {
        currentEnv->variables[name] = type;
    }
}

TypeInfo TypeChecker::resolveVariable(const std::string& name) {
    Environment* env = currentEnv;
    while (env) {
        if (env->variables.count(name)) {
            return env->variables[name];
        }
        env = env->enclosing;
    }
    return TypeInfo("Any");
}

void TypeChecker::declareFunction(const std::string& name, const FunctionSignature& sig) {
    if (currentEnv) {
        currentEnv->functions[name] = sig;
    }
}

void TypeChecker::predeclareLocalTasks(const std::vector<StmtPtr>& statements) {
    for (const auto& s : statements) {
        if (!s) continue;
        if (std::holds_alternative<TaskStmt*>(s->variant)) {
            auto task = std::get<TaskStmt*>(s->variant);
            FunctionSignature sig;
            for (const auto& p : task->params) sig.paramNames.push_back(p);
            for (const auto& t : task->paramTypes) sig.paramTypes.push_back(TypeInfo::fromAST(t));
            sig.returnType = TypeInfo::fromAST(task->returnType);
            sig.isVariadic = task->isVariadic;
            sig.isAsync = task->isAsync;
            sig.attributes = task->attributes;
            size_t minArgs = 0;
            for (const auto& dv : task->defaultValues) {
                if (!dv) minArgs++;
            }
            sig.minArgs = minArgs;
            declareFunction(task->name, sig);
        }
    }
}

FunctionSignature* TypeChecker::resolveFunction(const std::string& name) {
    Environment* env = currentEnv;
    while (env) {
        if (env->functions.count(name)) {
            return &env->functions[name];
        }
        env = env->enclosing;
    }
    return nullptr;
}

void TypeChecker::registerBuiltinSignatures(const std::vector<std::string>& builtins) {
    bool hasDateTime = false;
    for (const auto& name : builtins) {
        if (name == "DateTime") {
            hasDateTime = true;
            break;
        }
    }
    if (!hasDateTime) return;

    const TypeInfo num("number");
    const TypeInfo str("string");
    const TypeInfo dt("DateTime");

    FunctionSignature dtCtor;
    dtCtor.returnType = dt;
    dtCtor.overloads = {
        {},
        {num},
        {num, num, num},
        {num, num, num, num, num, num},
    };
    declareFunction("DateTime", dtCtor);

    auto addMethod = [&](const std::string& methodName,
                         std::vector<std::string> paramNames,
                         std::vector<TypeInfo> paramTypes,
                         const TypeInfo& returnType) {
        FunctionSignature sig;
        sig.minArgs = paramTypes.size();
        sig.paramNames = std::move(paramNames);
        sig.paramTypes = std::move(paramTypes);
        sig.returnType = returnType;
        declareFunction("DateTime." + methodName, sig);
    };

    for (const char* getter : {"year", "month", "day", "hour", "minute", "second", "weekday", "timestamp"}) {
        addMethod(getter, {}, {}, num);
    }
    addMethod("toString", {}, {}, str);
    addMethod("format", {"fmt"}, {str}, str);
    addMethod("diff", {"other"}, {dt}, num);
    addMethod("addMs", {"ms"}, {num}, dt);
    addMethod("addSeconds", {"n"}, {num}, dt);
    addMethod("addDays", {"n"}, {num}, dt);
}

bool TypeChecker::check(const std::vector<StmtPtr>& statements,
                         const std::vector<std::string>& builtins,
                         const std::unordered_map<std::string, TypeInfo>& knownGlobals) {
    hadError = false;
    hasImports = false;
    declaredModels.clear();
    currentEnv = new Environment();
    
    for (const auto& builtin : builtins) {
        declareVariable(builtin, TypeInfo("Task"));
    }
    registerBuiltinSignatures(builtins);
    for (const auto& [name, type] : knownGlobals) {
        declareVariable(name, type);
    }

    // Constructor calls use the nearest init declared in the model hierarchy.
    // Gather declarations first so a child can extend a parent written later.
    std::unordered_map<std::string, ModelStmt*> modelDeclarations;
    std::function<void(const StmtPtr&)> collectModelDeclarations =
        [&](const StmtPtr& stmt) {
            if (!stmt) return;
            if (std::holds_alternative<ModelStmt*>(stmt->variant)) {
                auto* model = std::get<ModelStmt*>(stmt->variant);
                modelDeclarations[model->name] = model;
            } else if (std::holds_alternative<ExportStmt*>(stmt->variant)) {
                collectModelDeclarations(std::get<ExportStmt*>(stmt->variant)->inner);
            }
        };
    for (const auto& stmt : statements) collectModelDeclarations(stmt);
    auto effectiveInit = [&](ModelStmt* model) {
        std::unordered_set<std::string> seen;
        while (model && !model->hasInit && !model->parentName.empty() &&
               seen.insert(model->name).second) {
            auto parent = modelDeclarations.find(model->parentName);
            model = parent == modelDeclarations.end() ? nullptr : parent->second;
        }
        return model;
    };
    
    try {
        // First pass: declare all functions
    for (const auto& stmt : statements) {
        if (std::holds_alternative<TaskStmt*>(stmt->variant)) {
            auto task = std::get<TaskStmt*>(stmt->variant);
            FunctionSignature sig;
            for (const auto& p : task->params) sig.paramNames.push_back(p);
            for (const auto& t : task->paramTypes) sig.paramTypes.push_back(TypeInfo::fromAST(t));
            sig.returnType = TypeInfo::fromAST(task->returnType);
            sig.isVariadic = task->isVariadic;
            sig.isAsync = task->isAsync;
            sig.attributes = task->attributes;
            size_t minArgs = 0;
            for (const auto& dv : task->defaultValues) {
                if (!dv) minArgs++;
            }
            sig.minArgs = minArgs;
            
            declareFunction(task->name, sig);
        } else if (std::holds_alternative<ModelStmt*>(stmt->variant)) {
            auto model = std::get<ModelStmt*>(stmt->variant);
            ModelStmt* initModel = effectiveInit(model);
            declaredModels.insert(model->name);
            FunctionSignature sig;
            if (initModel) {
                for (const auto& p : initModel->initParams) sig.paramNames.push_back(p);
                for (const auto& t : initModel->initParamTypes) sig.paramTypes.push_back(TypeInfo::fromAST(t));
            }
            sig.returnType = TypeInfo(model->name);
            size_t initMinArgs = 0;
            if (initModel) for (const auto& dv : initModel->initDefaultValues) {
                if (!dv) initMinArgs++;
            }
            sig.minArgs = initMinArgs;
            declareFunction(model->name, sig);
            
            // Register init as a callable method for super.init()
            FunctionSignature initSig;
            if (initModel) {
                for (const auto& p : initModel->initParams) initSig.paramNames.push_back(p);
                for (const auto& t : initModel->initParamTypes) initSig.paramTypes.push_back(TypeInfo::fromAST(t));
            }
            initSig.returnType = TypeInfo("Any");
            initSig.minArgs = initMinArgs;
            declareFunction(model->name + ".init", initSig);
            
            // Register explicit member declarations
            for (const auto& member : model->members) {
                if (member.isMethod) {
                    FunctionSignature methodSig;
                    for (const auto& p : member.params) methodSig.paramNames.push_back(p);
                    for (const auto& t : member.paramTypes) methodSig.paramTypes.push_back(TypeInfo::fromAST(t));
                    methodSig.returnType = TypeInfo::fromAST(member.typeHint);
                    methodSig.attributes = member.attributes;
                    size_t methodMinArgs = 0;
                    for (const auto& dv : member.defaultValues) {
                        if (!dv) methodMinArgs++;
                    }
                    methodSig.minArgs = methodMinArgs;
                    declareFunction(model->name + "." + member.name, methodSig);
                } else {
                    TypeInfo propType = TypeInfo::fromAST(member.typeHint);
                    declareVariable(model->name + "." + member.name, propType);
                }
            }

            // Register self.xxx properties from init body and all method bodies
            // so that checkPropertyAccess can resolve them at type-check time.
            std::function<void(const std::vector<StmtPtr>&)> scanBodyForSelfProps =
                [&](const std::vector<StmtPtr>& body) {
                    for (const auto& s : body) {
                        if (!s) continue;
                        // ExpressionStmt wrapping a SetExpr (self.xxx = ...)
                        if (std::holds_alternative<ExpressionStmt*>(s->variant)) {
                            auto exprStmt = std::get<ExpressionStmt*>(s->variant);
                            if (exprStmt->expr &&
                                std::holds_alternative<SetExpr*>(exprStmt->expr->variant)) {
                                auto setExpr = std::get<SetExpr*>(exprStmt->expr->variant);
                                if (setExpr->object &&
                                    std::holds_alternative<SelfExpr*>(setExpr->object->variant)) {
                                    std::string key = model->name + "." + setExpr->name;
                                    if (!currentEnv->variables.count(key))
                                        declareVariable(key, TypeInfo("Any"));
                                }
                            }
                        }
                        // Also recurse into block bodies (when/while/etc.)
                        if (std::holds_alternative<BlockStmt*>(s->variant)) {
                            scanBodyForSelfProps(std::get<BlockStmt*>(s->variant)->statements);
                        } else if (std::holds_alternative<WhenStmt*>(s->variant)) {
                            auto ws = std::get<WhenStmt*>(s->variant);
                            if (ws->thenBranch) scanBodyForSelfProps({ws->thenBranch});
                            if (ws->elseBranch) scanBodyForSelfProps({ws->elseBranch});
                        }
                    }
                };

            // Scan init body
            scanBodyForSelfProps(model->initBody);

            // Scan all method bodies too (self.xxx set in non-init methods)
            for (const auto& member : model->members) {
                if (member.isMethod) {
                    scanBodyForSelfProps(member.body);
                }
            }

        } else if (std::holds_alternative<StructStmt*>(stmt->variant)) {
            auto structStmt = std::get<StructStmt*>(stmt->variant);
            FunctionSignature sig;
            for (size_t i = 0; i < structStmt->fields.size(); ++i) {
                sig.paramNames.push_back(structStmt->fields[i]);
                TypeInfo fieldType = TypeInfo::fromAST(structStmt->types[i]);
                sig.paramTypes.push_back(fieldType);
                declareVariable(structStmt->name + "." + structStmt->fields[i], fieldType);
            }
            sig.returnType = TypeInfo(structStmt->name);
            declareFunction(structStmt->name, sig);
        } else if (std::holds_alternative<InterfaceStmt*>(stmt->variant)) {
            auto interfaceStmt = std::get<InterfaceStmt*>(stmt->variant);
            declareVariable(interfaceStmt->name, TypeInfo("Interface"));
            for (const auto& method : interfaceStmt->methods) {
                FunctionSignature methodSig;
                for (const auto& p : method.params) methodSig.paramNames.push_back(p);
                for (const auto& t : method.paramTypes) methodSig.paramTypes.push_back(TypeInfo::fromAST(t));
                methodSig.returnType = TypeInfo::fromAST(method.returnType);
                declareFunction(interfaceStmt->name + "." + method.name, methodSig);
            }
        } else if (std::holds_alternative<ExportStmt*>(stmt->variant)) {
            auto exportStmt = std::get<ExportStmt*>(stmt->variant);
            if (!exportStmt->inner) {
                continue;
            }
            std::vector<StmtPtr> innerVec;
            innerVec.push_back(exportStmt->inner);
            // Recursively process the inner statement for declarations
            auto tempEnv = currentEnv; // Keep environment
            std::vector<StmtPtr> tempStatements = innerVec;
            for (const auto& innerStmt : tempStatements) {
                if (std::holds_alternative<TaskStmt*>(innerStmt->variant)) {
                    auto task = std::get<TaskStmt*>(innerStmt->variant);
                    FunctionSignature sig;
                    for (const auto& p : task->params) sig.paramNames.push_back(p);
                    for (const auto& t : task->paramTypes) sig.paramTypes.push_back(TypeInfo::fromAST(t));
                    sig.returnType = TypeInfo::fromAST(task->returnType);
                    sig.isVariadic = task->isVariadic;
                    sig.isAsync = task->isAsync;
                    sig.attributes = task->attributes;
                    size_t minArgs = 0;
                    for (const auto& dv : task->defaultValues) {
                        if (!dv) minArgs++;
                    }
                    sig.minArgs = minArgs;
                    declareFunction(task->name, sig);
                } else if (std::holds_alternative<ModelStmt*>(innerStmt->variant)) {
                    auto model = std::get<ModelStmt*>(innerStmt->variant);
                    ModelStmt* initModel = effectiveInit(model);
                    declaredModels.insert(model->name);
                    FunctionSignature sig;
                    if (initModel) {
                        for (const auto& p : initModel->initParams) sig.paramNames.push_back(p);
                        for (const auto& t : initModel->initParamTypes) sig.paramTypes.push_back(TypeInfo::fromAST(t));
                    }
                    size_t initMinArgs = 0;
                    if (initModel) {
                        for (const auto& dv : initModel->initDefaultValues) {
                            if (!dv) initMinArgs++;
                        }
                    }
                    sig.minArgs = initMinArgs;
                    sig.returnType = TypeInfo(model->name);
                    declareFunction(model->name, sig);

                    FunctionSignature initSig;
                    if (initModel) {
                        for (const auto& p : initModel->initParams) initSig.paramNames.push_back(p);
                        for (const auto& t : initModel->initParamTypes) initSig.paramTypes.push_back(TypeInfo::fromAST(t));
                    }
                    initSig.returnType = TypeInfo("Any");
                    initSig.minArgs = initMinArgs;
                    declareFunction(model->name + ".init", initSig);
                    
                    for (const auto& member : model->members) {
                        if (member.isMethod) {
                            FunctionSignature methodSig;
                            for (const auto& p : member.params) methodSig.paramNames.push_back(p);
                            for (const auto& t : member.paramTypes) methodSig.paramTypes.push_back(TypeInfo::fromAST(t));
                            methodSig.returnType = TypeInfo::fromAST(member.typeHint);
                            methodSig.attributes = member.attributes;
                            size_t methodMinArgs = 0;
                            for (const auto& dv : member.defaultValues) {
                                if (!dv) methodMinArgs++;
                            }
                            methodSig.minArgs = methodMinArgs;
                            declareFunction(model->name + "." + member.name, methodSig);
                        } else {
                            TypeInfo propType = TypeInfo::fromAST(member.typeHint);
                            declareVariable(model->name + "." + member.name, propType);
                        }
                    }

                    std::function<void(const std::vector<StmtPtr>&)> scanBodyForSelfProps =
                        [&](const std::vector<StmtPtr>& body) {
                            for (const auto& s : body) {
                                if (!s) continue;
                                if (std::holds_alternative<ExpressionStmt*>(s->variant)) {
                                    auto exprStmt = std::get<ExpressionStmt*>(s->variant);
                                    if (exprStmt->expr &&
                                        std::holds_alternative<SetExpr*>(exprStmt->expr->variant)) {
                                        auto setExpr = std::get<SetExpr*>(exprStmt->expr->variant);
                                        if (setExpr->object &&
                                            std::holds_alternative<SelfExpr*>(setExpr->object->variant)) {
                                            std::string key = model->name + "." + setExpr->name;
                                            if (!currentEnv->variables.count(key))
                                                declareVariable(key, TypeInfo("Any"));
                                        }
                                    }
                                }
                                if (std::holds_alternative<BlockStmt*>(s->variant)) {
                                    scanBodyForSelfProps(std::get<BlockStmt*>(s->variant)->statements);
                                } else if (std::holds_alternative<WhenStmt*>(s->variant)) {
                                    auto ws = std::get<WhenStmt*>(s->variant);
                                    if (ws->thenBranch) scanBodyForSelfProps({ws->thenBranch});
                                    if (ws->elseBranch) scanBodyForSelfProps({ws->elseBranch});
                                }
                            }
                        };
                    scanBodyForSelfProps(model->initBody);
                    for (const auto& member : model->members) {
                        if (member.isMethod) scanBodyForSelfProps(member.body);
                    }
                } else if (std::holds_alternative<InterfaceStmt*>(innerStmt->variant)) {
                    auto interfaceStmt = std::get<InterfaceStmt*>(innerStmt->variant);
                    declareVariable(interfaceStmt->name, TypeInfo("Interface"));
                    for (const auto& method : interfaceStmt->methods) {
                        FunctionSignature methodSig;
                        for (const auto& p : method.params) methodSig.paramNames.push_back(p);
                        for (const auto& t : method.paramTypes) methodSig.paramTypes.push_back(TypeInfo::fromAST(t));
                        methodSig.returnType = TypeInfo::fromAST(method.returnType);
                        declareFunction(interfaceStmt->name + "." + method.name, methodSig);
                    }
                } else if (std::holds_alternative<StructStmt*>(innerStmt->variant)) {
                    auto structStmt = std::get<StructStmt*>(innerStmt->variant);
                    FunctionSignature sig;
                    for (size_t i = 0; i < structStmt->fields.size(); ++i) {
                        sig.paramNames.push_back(structStmt->fields[i]);
                        TypeInfo fieldType = TypeInfo::fromAST(structStmt->types[i]);
                        sig.paramTypes.push_back(fieldType);
                        declareVariable(structStmt->name + "." + structStmt->fields[i], fieldType);
                    }
                    sig.returnType = TypeInfo(structStmt->name);
                    declareFunction(structStmt->name, sig);
                }
            }
        }
    }
    
    // Second pass: check body
    for (const auto& stmt : statements) {
        checkStmt(stmt);
    }
    } catch (const std::runtime_error&) {
        // Error already logged by DepthGuard
    }
    
    // Snapshot before delete: declaredGlobals() serves this copy, since
    // currentEnv is about to be freed and nulled and is never valid by the
    // time a caller can ask for it.
    lastCheckedGlobals = currentEnv->variables;
    delete currentEnv;
    currentEnv = nullptr;
    return !hadError;
}
