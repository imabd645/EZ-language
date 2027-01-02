#include "runtime/NumberFormat.h"
#include "runtime/objects/EZObjects.h"
#include "gc/CycleCollector.h"
#include "eventloop/EventLoop.h"
#include "vm/BytecodeVM.h"
#include "builtins/Deprecation.h"
#include "compiler/BytecodeCompiler.h"
#include "runtime/Utf8.h"
#include "runtime/Value.h"
#include "runtime/EZFuture.h"
#include <iostream>
#include <cmath>
#include <limits>
#include <chrono>

// EZ's wrapping integer semantics live in one shared header so that the VM and
// the compiler's constant folder cannot drift apart (see utils/WrapArith.h).
#include "utils/WrapArith.h"
#include <algorithm>
#include <iterator>
#include <cctype>
#include <shared_mutex>

// ── Suggestions for a name that was not found ────────────────────────────────
//
// "Property 'lenght' does not exist" is correct and the reader still has to go
// and look at the model to see what it should have been. A misspelling is by
// far the most likely cause of a name miss, so the candidates are worth
// searching: the fix is usually two characters away.
namespace {

std::string runtimePlatformName() {
#ifdef _WIN32
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#elif defined(__linux__)
    return "linux";
#else
    return "posix";
#endif
}

void emitDeclarationWarnings(const BytecodeFunctionPtr& function) {
    if (BytecodeCompiler::suppressWarnings) return;
    const auto& attributes = function->attributes;
    if (!attributes) return;

    const std::string keyPrefix = "decl:" + std::to_string(reinterpret_cast<std::uintptr_t>(attributes.get())) + ":";

    if (attributes->deprecated &&
        attributes->markWarningEmitted(EZ_WARNING_DEPRECATED)) {
        emitWarningOnce(keyPrefix + "deprecated",
                        "task '" + function->name + "' is deprecated: " + attributes->deprecatedMessage);
    }
    if (attributes->unsafe && attributes->markWarningEmitted(EZ_WARNING_UNSAFE)) {
        std::string msg = "task '" + function->name + "' is marked @unsafe";
        if (!attributes->unsafeReason.empty()) msg += ": " + attributes->unsafeReason;
        emitWarningOnce(keyPrefix + "unsafe", msg);
    }
    if (attributes->unstable && attributes->markWarningEmitted(EZ_WARNING_UNSTABLE)) {
        std::string msg = "task '" + function->name + "' is marked @unstable";
        if (!attributes->unstableReason.empty()) msg += ": " + attributes->unstableReason;
        emitWarningOnce(keyPrefix + "unstable", msg);
    }
    if (attributes->experimental && attributes->markWarningEmitted(EZ_WARNING_EXPERIMENTAL)) {
        std::string msg = "task '" + function->name + "' is marked @experimental";
        if (!attributes->experimentalReason.empty()) msg += ": " + attributes->experimentalReason;
        emitWarningOnce(keyPrefix + "experimental", msg);
    }
    if (!attributes->platform.empty() &&
        attributes->platform != runtimePlatformName() &&
        attributes->markWarningEmitted(EZ_WARNING_PLATFORM)) {
        emitWarningOnce(keyPrefix + "platform",
                        "task '" + function->name + "' requires platform '" + attributes->platform +
                        "'; current platform is '" + runtimePlatformName() + "'");
    }
}

// Edit distance, abandoned as soon as it exceeds `limit`.
size_t ezNameDistance(const std::string& a, const std::string& b, size_t limit) {
    if (a == b) return 0;
    if (a.size() > b.size() + limit || b.size() > a.size() + limit) return limit + 1;

    std::vector<size_t> previous(b.size() + 1), current(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) previous[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        current[0] = i;
        size_t best = current[0];
        for (size_t j = 1; j <= b.size(); ++j) {
            size_t cost = (std::tolower((unsigned char)a[i - 1]) ==
                           std::tolower((unsigned char)b[j - 1])) ? 0 : 1;
            current[j] = std::min({ previous[j] + 1, current[j - 1] + 1, previous[j - 1] + cost });
            best = std::min(best, current[j]);
        }
        if (best > limit) return limit + 1;
        previous = current;
    }
    return previous[b.size()];
}

// "  Did you mean 'name'?" for the closest candidates, or "" if none is close
// enough to be worth guessing at.
std::string ezDidYouMean(const std::string& wanted, const std::vector<std::string>& candidates) {
    if (wanted.empty() || candidates.empty()) return "";
    // One edit for a short name: at two edits, a three-letter name matches
    // most other three-letter names and the suggestion is noise.
    size_t limit = wanted.size() <= 4 ? 1 : 2;

    std::vector<std::pair<size_t, std::string>> scored;
    for (const std::string& candidate : candidates) {
        if (candidate == wanted || candidate.empty()) continue;
        if (candidate.rfind("__", 0) == 0) continue;      // internals are not suggestions
        size_t d = ezNameDistance(wanted, candidate, limit);
        if (d <= limit) scored.push_back({ d, candidate });
    }
    if (scored.empty()) return "";
    std::sort(scored.begin(), scored.end());

    std::string out = "\n  Did you mean ";
    size_t shown = std::min<size_t>(scored.size(), 3);
    for (size_t i = 0; i < shown; ++i) {
        if (i) out += (i + 1 == shown) ? " or " : ", ";
        out += "'" + scored[i].second + "'";
    }
    return out + "?";
}

// What an instance actually has: its own fields plus every method it inherits.
std::vector<std::string> ezInstanceNames(const std::shared_ptr<EZInstance>& inst) {
    std::vector<std::string> names;
    if (!inst) return names;
    if (inst->shape) {
        std::shared_lock<std::shared_mutex> lk(inst->shape->transition_mutex);
        for (const auto& entry : inst->shape->propertyOffsets) names.push_back(entry.first);
    }
    for (auto klass = inst->klass; klass; klass = klass->parent) {
        for (const auto& entry : klass->methods) names.push_back(entry.first);
    }
    return names;
}

// Dictionary keys, capped: listing 400 keys buries the message.
//
// readMap rather than getMapCopy -- the copy would duplicate every Value in the
// dictionary just to read its keys, on an error path where the dictionary may
// be large.
std::vector<std::string> ezDictNames(const std::shared_ptr<EZDictionary>& dict) {
    std::vector<std::string> names;
    if (!dict) return names;
    dict->readMap([&names](const std::unordered_map<std::string, Value>& entries) {
        for (const auto& entry : entries) {
            names.push_back(entry.first);
            if (names.size() >= 256) break;
        }
    });
    return names;
}

} // namespace
using ezarith::wrapAdd;
using ezarith::wrapSub;
using ezarith::wrapMul;
using ezarith::wrapNeg;

// iter() and next() run as ordinary frames and their return value is used directly.
// An `async task` returns a future instead, which the loop would take for an item
// (and never see StopIteration), so reject it up front with a clear message.
static inline bool iteratorMethodIsAsync(const Value& method) {
    if (method.isClosure()) return method.asClosure()->function->isAsync;
    return false;
}

void BytecodeVM::run(size_t targetFrameCount) {
    if (frames.empty()) return;

    // Marks the dispatch as live for the whole of this call, including the
    // nested run() invocations that callFunction makes. While it is live the VM
    // records faults instead of throwing them -- see dispatchDepth_ in
    // BytecodeVM.h for why a C++ exception cannot be allowed to unwind here.
    DispatchScope dispatchScope(this);
    // targetFrameCount is the frame depth to run down to: RETURN leaves run()
    // once the frame at that depth has returned.
    //
    // 0 means "run every frame to completion" -- what the async resume paths
    // (OP_AWAIT's continuation, async task VMs) ask for. It previously fell back
    // to frames.size(), i.e. the depth *at the moment of resumption*, so
    // resuming a yielded `await` inside a function stopped the instant that
    // function returned and silently abandoned all of its callers: the awaiting
    // function's own code ran, then the program just ended with no error and
    // exit 0. Only a top-level `await` worked.
    size_t startingFrameCount = (targetFrameCount > 0) ? targetFrameCount : 1;
    CallFrame* frame = &frames.back();
    const uint8_t* ip = frame->ip;
    Value* stackTop = this->stackTop;
    bool tailCallKw = false;

    // Does the innermost try block belong to a frame THIS run() invocation owns?
    //
    // run(N) owns frames [N-1 .. back]. A TryBlock below that was registered by a
    // CALLER's frame, and this run must not jump into it: re-entrant calls
    // (constructors via instantiate(), FFI callbacks, sort comparators) push
    // their frames onto the same vector and then call run() again, but the
    // caller's tryStack is still visible. Unwinding into it from here resumed the
    // caller's bytecode inside the NESTED run, and callFunction() then rewound
    // the stack underneath it -- leaving the outer run to carry on with a
    // clobbered stack (a stale value sitting where a callee should be).
    //
    // When the handler is not ours, the exception is rethrown so it lands on the
    // dispatch level that owns the handler.
    // Chunks are shared by spawned closures. Once a second VM can use this
    // environment, bypass mutable cache entries and direct field-vector access.
    // The normal instance accessors hold prop_mutex during lookup and mutation.
    auto inlineCache = [this, &frame](uint16_t index) -> ICCacheEntry* {
        if (globalEnv->globalSlotsNeedSynchronization.load(std::memory_order_acquire))
            return nullptr;
        return &frame->function->chunk.icEntries[index];
    };

    auto ownsTryBlock = [&]() -> bool {
        return !tryStack.empty() && tryStack.back().frameIdx + 1 >= startingFrameCount;
    };

    // The human-readable text of a thrown value -- see BytecodeVM::describeException
    // for what it prefers and why (this local alias just keeps every call
    // site below unchanged).
    auto exceptionMessage = [this](const Value& exc) -> std::string {
        return describeException(exc);
    };

    auto reuseSelfTailCall = [this, &frame, &ip, &stackTop](const Value& callee,
                                                            const Value* args,
                                                            size_t argCount) -> bool {
        bool isSelfTailCall = false;
        const std::vector<std::shared_ptr<UpvalueObj>>* calleeUpvalues = nullptr;

        if (callee.isClosure()) {
            auto closure = callee.asClosure();
            if (closure && closure->function == frame->function) {
                isSelfTailCall = true;
                calleeUpvalues = &closure->upvalues;
            }
        } else if (callee.isFunction()) {
            auto function = callee.asFunction();
            if (function) {
                std::shared_lock<std::shared_mutex> lock(globalEnv->registryMutex);
                auto it = globalEnv->compiledFunctionCache.find(function.get());
                isSelfTailCall = it != globalEnv->compiledFunctionCache.end() &&
                                 it->second == frame->function;
            }
        }

        if (!isSelfTailCall) return false;

        const auto& function = frame->function;
        size_t frameArgCount = 0;
        Value restArgs;
        if (!function->isVariadic) {
            size_t minArity = function->arity > function->defaultParamCount
                ? function->arity - function->defaultParamCount
                : 0;
            if (argCount < minArity || argCount > function->arity) return false;
            frameArgCount = function->arity;
        } else {
            const size_t restIndex = function->arity > 0 ? function->arity - 1 : 0;
            std::vector<Value> restValues;
            if (argCount > restIndex) restValues.reserve(argCount - restIndex);
            for (size_t i = restIndex; i < argCount; ++i) {
                restValues.push_back(args[i]);
            }
            restArgs = Value::makeArray(restValues);
            frameArgCount = restIndex + 1;
        }

        if (frameArgCount > function->localCount) return false;

        Value* oldTop = stackTop;
        closeUpvalues(frame->slots);
        if (calleeUpvalues) frameUpvalues.back().upvalues = *calleeUpvalues;

        const size_t fixedArgCount = function->isVariadic
            ? frameArgCount - 1
            : frameArgCount;
        for (size_t i = 0; i < fixedArgCount; ++i) {
            frame->slots[i] = i < argCount ? args[i] : Value();
        }
        if (function->isVariadic) {
            frame->slots[frameArgCount - 1] = std::move(restArgs);
        }
        clearStackSlots(frame->slots + frameArgCount, frame->slots + function->localCount);
        stackTop = frame->slots + function->localCount;
        clearStackSlots(stackTop, oldTop);
        ip = function->chunk.code.data();
        return true;
    };

#define SYNC_IP() { if (!frames.empty()) frame->ip = ip; this->stackTop = stackTop; }
#define LOAD_FRAME() { frame = &frames.back(); ip = frame->ip; stackTop = this->stackTop; }
#define REFRESH_FRAME() { frame = &frames.back(); }

#define CHECK_VISIBILITY(klass, propName) { \
    auto it = (klass)->visibility.find(propName); \
    if (it != (klass)->visibility.end() && !it->second) { \
        bool allowed = false; \
        if (!frame->function->className.empty()) { \
            auto currentClass = (klass); \
            while (currentClass) { \
                if (currentClass->name == frame->function->className) { \
                    allowed = true; \
                    break; \
                } \
                currentClass = currentClass->parent; \
            } \
        } \
        if (!allowed) { \
            SYNC_IP(); \
            runtimeError("Cannot access hidden member '" + (propName) + "' of model '" + (klass)->name + "'."); \
            RAISE_FAULT(); \
        } \
    } \
}

#define READ_BYTE()   (*ip++)
#define READ_SHORT()  (ip += 2, (uint16_t)((ip[-2] << 8) | ip[-1]))
#define READ_INT()    (ip += 4, (uint32_t)((ip[-4] << 24) | (ip[-3] << 16) | (ip[-2] << 8) | ip[-1]))
#define READ_CONST()  (frame->function->chunk.getConstant(READ_SHORT()))

#if defined(__GNUC__) && !defined(__clang__)
    static void* dispatchTable[] = {
        &&handle_LOAD_CONST, &&handle_LOAD_LOCAL, &&handle_STORE_LOCAL, &&handle_LOAD_UPVALUE,
        &&handle_STORE_UPVALUE, &&handle_LOAD_GLOBAL, &&handle_STORE_GLOBAL, &&handle_LOAD_PROPERTY,
        &&handle_STORE_PROPERTY, &&handle_POP, &&handle_DUP, &&handle_DUP2,
        &&handle_LOAD_NIL, &&handle_LOAD_TRUE, &&handle_LOAD_FALSE, &&handle_LOAD_ZERO,
        &&handle_LOAD_ONE, &&handle_LOAD_EMPTY_STR, &&handle_INC_LOCAL, &&handle_DEC_LOCAL, &&handle_ADD, &&handle_SUB,
        &&handle_MUL, &&handle_DIV, &&handle_MOD, &&handle_POW,
        &&handle_NEGATE, &&handle_BIT_AND, &&handle_BIT_OR, &&handle_BIT_XOR,
        &&handle_BIT_NOT, &&handle_SHIFT_LEFT, &&handle_SHIFT_RIGHT, &&handle_EQUAL,
        &&handle_NOT_EQUAL, &&handle_LESS, &&handle_LESS_EQ, &&handle_GREATER,
        &&handle_GREATER_EQ, &&handle_NOT, &&handle_JUMP, &&handle_JUMP_IF_FALSE,
        &&handle_JUMP_IF_TRUE, &&handle_JUMP_IF_NIL, &&handle_JUMP_IF_NOT_NIL, &&handle_LOOP, &&handle_CALL, &&handle_TAIL_CALL, &&handle_CALL_KW,
        &&handle_RETURN, &&handle_CLOSURE, &&handle_CLOSE_UPVALUE, &&handle_MAKE_ARRAY,
        &&handle_BUILD_TUPLE, &&handle_MAKE_DICT, &&handle_INDEX_GET, &&handle_INDEX_SET, &&handle_ARRAY_APPEND,
        &&handle_ARRAY_EXTEND, &&handle_CALL_SPREAD, &&handle_NEW_INSTANCE, &&handle_GET_METHOD, &&handle_SUPER, &&handle_SUPER_CALL,
        &&handle_GET_ITER, &&handle_GET_DICT_ITER, &&handle_ITER_NEXT, &&handle_ITER_HAS_NEXT, &&handle_TRY_START,
        &&handle_TRY_END, &&handle_THROW, &&handle_FINALLY_START, &&handle_FINALLY_END, &&handle_TO_STRING, &&handle_PRINT, &&handle_CLOCK,
        &&handle_TYPE_OF, &&handle_IS_INSTANCE_OF, &&handle_OP_AWAIT, &&handle_MAKE_INTERFACE, &&handle_MAKE_CLASS, &&handle_BREAKPOINT, &&handle_LINE,
        &&handle_HAS_GLOBAL,
        &&handle_LOAD_GLOBAL_SLOT,
        &&handle_STORE_GLOBAL_SLOT,
        &&handle_LOOP_LESS_EQ_LOCAL,
        &&handle_LOOP_GREATER_EQ_LOCAL,
        &&handle_INTERCEPTED_STORE_PROPERTY,
        &&handle_RATELIMIT_CHECK,
        &&handle_GET_CACHED_RESULT,
        &&handle_STORE_CACHED_RESULT,
        // Must stay in the same order as the OpCode enum: this table is indexed
        // by the raw opcode byte, so an entry out of position dispatches the
        // wrong handler.
        &&handle_LOAD_LOCAL_W,
        &&handle_STORE_LOCAL_W,
        &&handle_MEMBER_IN,
        &&handle_ADD_LOCAL_LOCAL,
        &&handle_SUB_LOCAL_LOCAL,
        &&handle_INC_LOCAL_BY,
        &&handle_ADD_GLOBAL_LOCAL,
        &&handle_PRINT_STR,
        &&handle_INVOKE_METHOD,
        &&handle_END,
        &&handle_MAKE_ITERATOR,
        &&handle_MAKE_DICT_ITERATOR,
        &&handle_ITER_NEXT_VALUE,
        &&handle_ITER_CHECK_DONE,
        &&handle_ITER_NORMALIZE,
        &&handle_TAIL_CALL_SPREAD,
        &&handle_TAIL_CALL_KW
    };
    // Tracing is off in every normal run, so mark the check cold: the compiler
    // keeps the cerr call out of line instead of inlining an I/O path into the
    // hottest loop in the interpreter. (--trace still works.)
    // A helper (doIndexGet, doAdd, ...) that faulted set running=false via
    // runtimeError and caught the C++ exception in its own simple frame, rather
    // than letting it unwind through this computed-goto dispatch -- whose goto*-
    // based control flow corrupts run()'s exception landing-pad tables, so a throw
    // from deep in the dispatch skipped run()'s own catch and crashed the process
    // (reliably, under the libuv event loop that drives every ezweb handler).
    // Route the fault to the unwinder here, which is a plain goto -- no C++
    // exception crosses the dispatch. running is set false ONLY on a fault, so
    // this is a correct signal.
    #define DISPATCH() { \
        ++instructionCount; \
        if (__builtin_expect(maxInstructions > 0 && instructionCount >= maxInstructions, 0)) { \
            maxInstructions = 0; \
            throwException("SecurityError", "Instruction limit exceeded (CPU budget exhausted)", 0, ""); \
            goto handle_vm_fault; \
        } \
        if (__builtin_expect(taskFuture && taskFuture->cancellationSignalled() && taskFuture->takeCancellationRequest(), 0)) { \
            throwException("Cancelled", "Task was cancelled", 0, ""); \
            goto handle_vm_fault; \
        } \
        if (__builtin_expect(!running, 0)) goto handle_vm_fault; \
        if (__builtin_expect(traceExecution, 0)) std::cerr << "[VM-TRACE] OP: " << (int)(*ip) << " at IP: " << (void*)ip << std::endl; \
        goto *dispatchTable[READ_BYTE()]; \
    }
    #define INTERPRET_LOOP DISPATCH();
    #define CASE_CODE(name) handle_##name:
#else
    #define DISPATCH() { \
        if (__builtin_expect(!running, 0)) goto handle_vm_fault; \
        break; \
    }
    #define INTERPRET_LOOP uint8_t instruction = 0; \
        while (running && !frames.empty() && frames.size() >= startingFrameCount) { \
        ++instructionCount; \
        if (maxInstructions > 0 && instructionCount >= maxInstructions) { \
            maxInstructions = 0; \
            throwException("SecurityError", "Instruction limit exceeded (CPU budget exhausted)", 0, ""); \
            goto handle_vm_fault; \
        } \
        if (taskFuture && taskFuture->cancellationSignalled() && taskFuture->takeCancellationRequest()) { \
            throwException("Cancelled", "Task was cancelled", 0, ""); \
            goto handle_vm_fault; \
        } \
        if (traceExecution) std::cerr << "[VM-TRACE] OP: " << (int)(*ip) << " at IP: " << (void*)ip << std::endl; \
        instruction = READ_BYTE(); \
        switch (static_cast<OpCode>(instruction))
    #define CASE_CODE(name) case OpCode::name:
#endif

// Deliver a fault that runtimeError() or throwException() has just recorded to
// whichever EZ `catch` owns it.
//
// EVERY fault site inside run() must end with this rather than `return`.
// Returning leaves run() on the spot, so handle_vm_fault never runs and the
// enclosing `try` never sees the error. Worse, it died *silently*: runtimeError
// only prints a report when there is no handler at all, so a program with a try
// block around the failing line exited 70 with no message whatsoever --
//
//     n = someDict["missing"]        # nil
//     try { give n.field } catch (e) { give "caught" }   # never reached
//
// The label is function-scoped, so this works under both the computed-goto and
// the switch dispatch.
#define RAISE_FAULT() goto handle_vm_fault

    // Use a normal goto here when leaving a handler with live C++ objects.
    // GCC computed goto (DISPATCH) skips destructors, leaking Value references.
    dispatch_start:
    try {
        INTERPRET_LOOP {
                CASE_CODE(LOAD_CONST) {
                    uint16_t idx = READ_SHORT();
                    // Guard against a corrupt/hostile bytecode constant index
                    // (e.g. from a tampered .ezc bundle). Predictable branch, so
                    // effectively free for valid bytecode.
                    if (__builtin_expect(idx >= frame->function->chunk.resolvedConstants.size(), 0)) {
                        SYNC_IP();
                        runtimeError("Invalid bytecode: constant index out of range");
                        RAISE_FAULT();
                    }
                    *stackTop++ = frame->function->chunk.resolvedConstants[idx];
                    DISPATCH();
                }

                CASE_CODE(LOAD_LOCAL) {
                    uint8_t slot = READ_BYTE();
                    *stackTop++ = frame->slots[slot];
                    DISPATCH();
                }
                CASE_CODE(STORE_LOCAL) {
                    uint8_t slot = READ_BYTE();
                    frame->slots[slot] = *(stackTop - 1);
                    DISPATCH();
                }

                // Wide forms, for functions with more than 256 locals. The
                // compiler emits these only when the slot will not fit in a
                // byte, so the narrow cases above stay the hot path.
                CASE_CODE(LOAD_LOCAL_W) {
                    uint16_t slot = READ_SHORT();
                    *stackTop++ = frame->slots[slot];
                    DISPATCH();
                }
                CASE_CODE(STORE_LOCAL_W) {
                    uint16_t slot = READ_SHORT();
                    frame->slots[slot] = *(stackTop - 1);
                    DISPATCH();
                }

                // needle in haystack -> bool
                //
                // Reads the way the rest of the language does -- `when not (k in
                // b)` rather than `when not has_key(b, k)`. What it means
                // depends on the container, matching how each is normally asked
                // about:
                //   array/tuple : does any ELEMENT equal the needle
                //   dictionary  : is the needle a KEY (the useful question; the
                //                 values are reachable, the keys are the index)
                //   string      : is the needle a SUBSTRING
                CASE_CODE(MEMBER_IN) {
                    {
                        Value haystack = *(--stackTop);
                        Value needle   = *(--stackTop);
                        bool found = false;

                        if (haystack.isArray()) {
                            const auto& arr = haystack.asArray();
                            for (size_t i = 0; i < arr.size(); ++i) {
                                if (arr[i].equals(needle)) { found = true; break; }
                            }
                        } else if (haystack.isTuple()) {
                            const auto& tup = haystack.asTuple();
                            for (size_t i = 0; i < tup.size(); ++i) {
                                if (tup[i].equals(needle)) { found = true; break; }
                            }
                        } else if (haystack.isDictionary()) {
                            // Any value can be written as a key, and keys are
                            // stored as strings, so compare on the same
                            // stringification the subscript uses.
                            found = haystack.asDictionaryPtr()->has(needle.toString());
                        } else if (haystack.isString()) {
                            if (!needle.isString()) {
                                SYNC_IP();
                                throwException("TypeError",
                                    "'in' on a string expects a string on the left, got " +
                                    needle.typeName());
                                RAISE_FAULT();
                            }
                            found = haystack.asString().find(needle.asString()) != std::string::npos;
                        } else {
                            SYNC_IP();
                            throwException("TypeError",
                                "'in' expects an array, tuple, dictionary or string on the "
                                "right, got " + haystack.typeName());
                            RAISE_FAULT();
                        }
                        *stackTop++ = Value(found);
                    }
                    DISPATCH();
                }

                CASE_CODE(LOAD_UPVALUE) {
                    uint8_t slot = READ_BYTE();
                    const ClosureState& cs = frameUpvalues.back();
                    if (__builtin_expect(slot < cs.upvalues.size() && cs.upvalues[slot] != nullptr, 1)) {
                        Value* loc = cs.upvalues[slot]->location.load();
                        if (loc) {
                            *stackTop++ = *loc;
                        } else {
                            *stackTop++ = cs.upvalues[slot]->closed;
                        }
                    } else {
                        *stackTop++ = Value();
                    }
                    DISPATCH();
                }
                CASE_CODE(STORE_UPVALUE) {
                    uint8_t slot = READ_BYTE();
                    ClosureState& cs = frameUpvalues.back();
                    if (__builtin_expect(slot < cs.upvalues.size() && cs.upvalues[slot] != nullptr, 1)) {
                        Value* loc = cs.upvalues[slot]->location.load();
                        if (loc) {
                            *loc = *(stackTop - 1);
                        } else {
                            cs.upvalues[slot]->closed = *(stackTop - 1);
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(LOAD_GLOBAL) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        const std::string& name = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        Value v;
                        if (!globalEnv->getIfExists(name, v)) {
                            SYNC_IP();
                            std::string suggestion = ezDidYouMean(name, globalEnv->getAllNames());
                            runtimeError("Undefined variable '" + name + "'" + suggestion);
                            RAISE_FAULT();
                        }
                        *stackTop++ = v;
                    }
                    DISPATCH();
                }

                CASE_CODE(STORE_GLOBAL) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        const std::string& name = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        globalEnv->assign(name, *(stackTop - 1));
                    }
                    DISPATCH();
                }

                CASE_CODE(HAS_GLOBAL) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        const std::string& name = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        *stackTop++ = Value(globalEnv->contains(name));
                    }
                    DISPATCH();
                }

                CASE_CODE(LOAD_GLOBAL_SLOT) {
                    {
                        uint16_t slot = READ_SHORT();
                        if (globalEnv->globalSlotsNeedSynchronization.load(std::memory_order_acquire)) {
                            std::shared_lock<std::shared_mutex> lock(globalEnv->slotMutex);
                            if (__builtin_expect(slot < globalEnv->globalSlots.size(), 1)) {
                                *stackTop++ = globalEnv->globalSlots[slot];
                            } else {
                                *stackTop++ = Value();
                            }
                        } else if (__builtin_expect(slot < globalEnv->globalSlots.size(), 1)) {
                            *stackTop++ = globalEnv->globalSlots[slot];
                        } else {
                            *stackTop++ = Value();
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(STORE_GLOBAL_SLOT) {
                    {
                        uint16_t slot = READ_SHORT();
                        if (globalEnv->globalSlotsNeedSynchronization.load(std::memory_order_acquire)) {
                            std::unique_lock<std::shared_mutex> lock(globalEnv->slotMutex);
                            if (__builtin_expect(slot < globalEnv->globalSlots.size(), 1)) {
                                globalEnv->globalSlots[slot] = *(stackTop - 1);
                            }
                        } else if (__builtin_expect(slot < globalEnv->globalSlots.size(), 1)) {
                            globalEnv->globalSlots[slot] = *(stackTop - 1);
                        }
                    }
                    DISPATCH();
                }

                // ——— Issue D: Fused loop-condition superinstructions ————————————————————
                // Replaces: LOAD_LOCAL i | LOAD_LOCAL end | LESS_EQ | JUMP_IF_FALSE exit
                // With one dispatch that reads locals directly — no stack push/pop.
                CASE_CODE(LOOP_LESS_EQ_LOCAL) {
                    uint8_t  loopSlot  = READ_BYTE();
                    uint8_t  endSlot   = READ_BYTE();
                    uint32_t exitOff   = READ_INT();
                    const Value& lv = frame->slots[loopSlot];
                    const Value& ev = frame->slots[endSlot];
                    // Integer fast path — covers 100% of repeat i=0 to N loops
                    if (__builtin_expect(lv.isInteger() && ev.isInteger(), 1)) {
                        if (lv.asInteger() > ev.asInteger()) ip += exitOff;
                    } else if (lv.isNumber() && ev.isNumber()) {
                        if (lv.asNumber() > ev.asNumber())  ip += exitOff;
                    } else {
                        // Fix 1.5: non-numeric loop variable is a programmer error, not a silent exit
                        SYNC_IP();
                        runtimeError("repeat loop variable must be numeric, got: " + lv.typeName());
                        RAISE_FAULT();
                    }
                    DISPATCH();
                }

                CASE_CODE(LOOP_GREATER_EQ_LOCAL) {
                    uint8_t  loopSlot  = READ_BYTE();
                    uint8_t  endSlot   = READ_BYTE();
                    uint32_t exitOff   = READ_INT();
                    const Value& lv = frame->slots[loopSlot];
                    const Value& ev = frame->slots[endSlot];
                    if (__builtin_expect(lv.isInteger() && ev.isInteger(), 1)) {
                        if (lv.asInteger() < ev.asInteger()) ip += exitOff;
                    } else if (lv.isNumber() && ev.isNumber()) {
                        if (lv.asNumber() < ev.asNumber())  ip += exitOff;
                    } else {
                        // Fix 1.5: non-numeric loop variable is a programmer error, not a silent exit
                        SYNC_IP();
                        runtimeError("repeat loop variable must be numeric, got: " + lv.typeName());
                        RAISE_FAULT();
                    }
                    DISPATCH();
                }

                CASE_CODE(LOAD_PROPERTY) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        uint16_t icIdx = READ_SHORT();
                        const std::string& propName = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        // Move, don't copy: a copy of an object Value is an atomic refcount
                        // bump, and asInstance() returned the pointer BY VALUE (a second
                        // one). Borrow the pointer held inside `obj` instead.
                        Value obj = std::move(*(--stackTop));
                        if (obj.isInstance()) {
                            const Value::InstancePtr& inst = std::get<Value::InstancePtr>(obj.m_data);
                            ICCacheEntry* ic = inlineCache(icIdx);

                            // 1. Fast path for instance properties (Shape IC)
                            if (ic && !ic->klass && ic->shape == inst->shape) {
                                *stackTop++ = inst->propertyValues[ic->offset];
                            }
                            // 2. Fast path for method bindings (Class IC)
                            else if (ic && ic->klass == inst->klass.get() && ic->shape == inst->shape) {
                                *stackTop++ = Value(std::make_shared<EZBoundMethod>(obj, ic->methodValue));
                            }
                            // 3. Slow path
                            else {
                                CHECK_VISIBILITY(inst->klass, propName);
                                // A FIELD takes precedence over a method of the
                                // same name, and getProperty() resolves it that
                                // way. Decide field-vs-method up front, because a
                                // function stored in a FIELD is a plain value and
                                // must NOT bind self -- only a declared method
                                // does. Binding a field-held function passed the
                                // instance as a hidden first argument, so calling
                                // it failed with "expected at most N args but got
                                // N+1", and it was mis-cached as a method so the
                                // fast path repeated the mistake.
                                bool isField = inst->hasProperty(propName);
                                Value val = inst->getProperty(propName);
                                // A field declared with a nil default (`hidden head:Node=nil`)
                                // is stored in the class member table as nil, and is not an
                                // instance property until first assigned. getProperty()
                                // returns nil for it, which is indistinguishable from "no
                                // such member", so reading a declared-but-unassigned nil
                                // field raised AttributeError. Check the class chain for the
                                // declaration before treating nil as missing.
                                bool declaredOnClass = false;
                                if (val.isNil() && !isField) {
                                    for (auto c = inst->klass; c; c = c->parent) {
                                        if (c->hasMethod(propName)) { declaredOnClass = true; break; }
                                    }
                                }
                                if (val.isNil() && !isField && !declaredOnClass) {
                                    // Last chance before failing: a __getattr__
                                    // on the class. Deliberately on the IC MISS
                                    // path -- a property that exists is served
                                    // by the shape/class cache above and never
                                    // reaches here, so the hook costs nothing
                                    // until an access would have failed anyway.
                                    Value hook = findGetattrHook(obj, propName);
                                    if (hook.isCallable()) {
                                        // Same shape as an overloaded operator:
                                        // lay out [callee, arg] and let the main
                                        // loop run the frame, so the hook's
                                        // RETURN lands its result exactly where
                                        // this property read should leave it.
                                        *stackTop++ = Value(std::make_shared<EZBoundMethod>(obj, hook));
                                        *stackTop++ = Value(propName);
                                        SYNC_IP();
                                        if (!dispatchCall(stackTop[-2], 1)) return;
                                        LOAD_FRAME();
                                        goto dispatch_start;
                                    }
                                    SYNC_IP();
                                    throwException("AttributeError",
                                        "'" + inst->klass->name + "' has no property or method '" + propName + "'" +
                                        ezDidYouMean(propName, ezInstanceNames(inst)));
                                    RAISE_FAULT();
                                }

                                if (isField) {
                                    // Cache as a shape (property) IC and return the
                                    // value untouched, function or not.
                                    size_t offset;
                                    if (ic && inst->shape->getOffset(propName, offset)) {
                                        ic->klass = nullptr;
                                        ic->methodValue = Value();
                                        ic->shape = inst->shape;
                                        ic->offset = offset;
                                    }
                                    *stackTop++ = val;
                                } else if (val.isFunction() || val.isClosure() || val.isNativeFunction()) {
                                    // An instance field can shadow this method after a shape transition.
                                    if (ic) {
                                        ic->shape = inst->shape;
                                        ic->klass = inst->klass.get();
                                        ic->methodValue = val;
                                    }
                                    *stackTop++ = Value(std::make_shared<EZBoundMethod>(obj, val));
                                } else {
                                    *stackTop++ = val;
                                }
                            }
                        } else if (obj.isDictionary()) {
                            // Two locked O(1) lookups instead of copying the whole
                            // map to read one key (which made dict.prop O(n), with a
                            // string copy + atomic refcount bump per entry).
                            auto dictPtr = obj.asDictionaryPtr();
                            Value found = dictPtr->get(propName);
                            if (!found.isNil() || dictPtr->has(propName)) {
                                *stackTop++ = found;
                            } else {
                                SYNC_IP();
                                throwException("KeyError",
                                    "no key '" + propName + "' in this dictionary" +
                                    ezDidYouMean(propName, ezDictNames(dictPtr)) +
                                    "\n  Hint: has_key(d, \"" + propName + "\") tests for a key without raising.");
                                RAISE_FAULT();
                            }
                        } else if (obj.isClass()) {
                            auto klass = obj.asClass();
                            CHECK_VISIBILITY(klass, propName);
                            if (klass->staticMembers.count(propName)) *stackTop++ = klass->staticMembers[propName];
                            else if (klass->methods.count(propName)) *stackTop++ = klass->methods[propName];
                            else if (propName == "name") *stackTop++ = Value(klass->name);
                            else {
                                // A STATIC __getattr__(cls, name) gets the
                                // last word, so a class can answer for names
                                // it never declared -- e.g. exposing a column
                                // handle as Model.column for query building,
                                // which otherwise needs an instance.
                                Value hook = findGetattrHook(obj, propName);
                                if (hook.isCallable()) {
                                    // Static: no self to bind, so the class
                                    // is passed explicitly as the first
                                    // argument. Layout is [callee, cls, name].
                                    *stackTop++ = hook;
                                    *stackTop++ = obj;
                                    *stackTop++ = Value(propName);
                                    SYNC_IP();
                                    if (!dispatchCall(stackTop[-3], 2)) return;
                                    LOAD_FRAME();
                                    goto dispatch_start;
                                }
                                SYNC_IP();
                                runtimeError("Static property or method '" + propName + "' does not exist on class '" + klass->name + "'");
                                RAISE_FAULT();
                            }
                        } else if (obj.isSuper()) {
                            auto super = obj.asSuper();
                            Value method = Value();
                            if (super->parentKlass->methods.count(propName)) {
                                method = super->parentKlass->methods[propName];
                            } else {
                                auto currentClass = super->parentKlass->parent;
                                while (currentClass) {
                                    if (currentClass->methods.count(propName)) {
                                        method = currentClass->methods[propName];
                                        break;
                                    }
                                    currentClass = currentClass->parent;
                                }
                            }
                            if (method.isNil()) {
                                SYNC_IP();
                                throwException("AttributeError",
                                    "no method '" + propName + "' anywhere in the parent chain");
                                RAISE_FAULT();
                            }
                            if (method.isFunction() || method.isClosure() || method.isNativeFunction()) *stackTop++ = Value(std::make_shared<EZBoundMethod>(Value(super->instance), method));
                            else *stackTop++ = method;
                        } else if (propName == "name" && (obj.isFunction() || obj.isClosure() || obj.isNativeFunction() || obj.isClass())) {
                            if (obj.isClosure()) {
                                *stackTop++ = Value(obj.asClosure()->function->name);
                            } else if (obj.isFunction()) {
                                *stackTop++ = Value(obj.asFunction()->name);
                            } else if (obj.isNativeFunction()) {
                                *stackTop++ = Value(obj.asNativeFunction()->name);
                            } else if (obj.isClass()) {
                                *stackTop++ = Value(obj.asClass()->name);
                            }
                        } else {
                            SYNC_IP();
                            throwException("TypeError",
                                "cannot read property '" + propName + "' of " +
                                (obj.isNil() ? std::string("nil") : "a " + obj.typeName() + " value") +
                                (obj.isNil() ? "\n  Hint: the value is nil -- check what produced it, not this line."
                                             : ""));
                            RAISE_FAULT();
                        }

                    }
                    DISPATCH();
                }

                CASE_CODE(STORE_PROPERTY) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        uint16_t icIdx = READ_SHORT();
                        const std::string& propName = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        Value value = std::move(*(--stackTop));
                        Value obj   = std::move(*(--stackTop));
                        // This op pops 2 and pushes 1, so the upper source slot
                        // (stackTop[1]) is left holding a stale copy that the
                        // following POP won't reach. Clear it so it doesn't keep
                        // the assigned object alive / defeat the GC.
                        stackTop[1] = Value();
                        if (obj.isInstance()) {
                            const Value::InstancePtr& inst = std::get<Value::InstancePtr>(obj.m_data);
                            // __setattr__ has to be consulted BEFORE the IC fast
                            // path: it exists so an object can observe what
                            // changed, which is worthless if a cached write can
                            // slip past it.
                            //
                            // The flag is tested inline so a class without a hook
                            // -- almost every class -- pays one predictable
                            // branch here and never makes the call.
                            if (__builtin_expect(inst->klass && inst->klass->hasSetattrHook, 0)) {
                                Value hook = findSetattrHook(obj, propName);
                                if (hook.isCallable()) {
                                    *stackTop++ = Value(std::make_shared<EZBoundMethod>(obj, hook));
                                    *stackTop++ = Value(propName);
                                    *stackTop++ = value;
                                    SYNC_IP();
                                    if (!dispatchCall(stackTop[-3], 2)) return;
                                    LOAD_FRAME();
                                    goto dispatch_start;
                                }
                            }
                            ICCacheEntry* ic = inlineCache(icIdx);
                            if (ic && ic->shape == inst->shape) {
                                inst->propertyValues[ic->offset] = value;
                            } else {
                                CHECK_VISIBILITY(inst->klass, propName);
                                inst->setProperty(propName, value);
                                size_t offset;
                                if (ic && inst->shape->getOffset(propName, offset)) {
                                    ic->shape = inst->shape;
                                    ic->offset = offset;
                                }
                            }
                        }
                        else if (obj.isClass()) {
                            CHECK_VISIBILITY(obj.asClass(), propName);
                            obj.asClass()->staticMembers[propName] = value;
                        }
                        else if (obj.isDictionary()) {
                            auto dictPtr = obj.asDictionaryPtr();
                            dictPtr->modifyMap([&](auto& m) { m[propName] = value; });
                        }
                        else {
                            SYNC_IP();
                            runtimeError("Cannot set property '" + propName + "' on " + obj.typeName());
                            RAISE_FAULT();
                        }
                        *stackTop++ = value;
                    }
                    DISPATCH();
                }

                CASE_CODE(INTERCEPTED_STORE_PROPERTY) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        uint16_t icIdx = READ_SHORT();
                        const std::string& propName = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        Value value = std::move(*(--stackTop));
                        Value obj   = std::move(*(--stackTop));
                        // Clear the stale upper source slot (pop-2/push-1); see
                        // STORE_PROPERTY.
                        stackTop[1] = Value();

                        if (!obj.isInstance()) {
                            if (obj.isClass()) {
                                CHECK_VISIBILITY(obj.asClass(), propName);
                                obj.asClass()->staticMembers[propName] = value;
                            } else if (obj.isDictionary()) {
                                auto dictPtr = obj.asDictionaryPtr();
                                dictPtr->modifyMap([&](auto& m) { m[propName] = value; });
                            } else {
                                SYNC_IP();
                                runtimeError("Cannot set property '" + propName + "' on " + obj.typeName());
                                RAISE_FAULT();
                            }
                            *stackTop++ = value;
                        } else {
                            const Value::InstancePtr& inst = std::get<Value::InstancePtr>(obj.m_data);
                            const auto& klass = inst->klass;

                            // This is the opcode the compiler actually emits for
                            // `obj.prop = value`, so the hook must be here as
                            // well as in STORE_PROPERTY -- and ahead of the
                            // no-behaviours fast path below, which would
                            // otherwise bypass it for every ordinary class.
                            // Flag tested inline; see STORE_PROPERTY.
                            if (__builtin_expect(klass && klass->hasSetattrHook, 0)) {
                                Value hook = findSetattrHook(obj, propName);
                                if (hook.isCallable()) {
                                    *stackTop++ = Value(std::make_shared<EZBoundMethod>(obj, hook));
                                    *stackTop++ = Value(propName);
                                    *stackTop++ = value;
                                    SYNC_IP();
                                    if (!dispatchCall(stackTop[-3], 2)) return;
                                    LOAD_FRAME();
                                    goto dispatch_start;
                                }
                            }

                            if (!klass->behaviors.any()) {
                                ICCacheEntry* ic = inlineCache(icIdx);
                                // Hit: shape AND class match. The visibility check
                                // depends only on (class, name, this site's function),
                                // so it was already proven when the entry was filled.
                                // (Shapes are rooted globally, so shape alone does not
                                // identify the class.)
                                if (ic && ic->shape == inst->shape && ic->klass == klass.get()) {
                                    inst->propertyValues[ic->offset] = value;
                                } else {
                                    CHECK_VISIBILITY(klass, propName);
                                    inst->setProperty(propName, value);
                                    size_t offset;
                                    if (ic && inst->shape->getOffset(propName, offset)) {
                                        ic->shape = inst->shape;
                                        ic->klass = klass.get();
                                        ic->offset = offset;
                                    }
                                }
                                *stackTop++ = std::move(value);
                            } else {
                                if (klass->behaviors.validated) {
                                    for (const auto& v : klass->validators) {
                                        if (v.field != propName) continue;
                                        bool ok = false;
                                        if (v.rule == "notnull") {
                                            ok = !value.isNil();
                                        } else if (v.rule == "minlen") {
                                            ok = value.isString() && (long long)value.asString().size() >= v.param.asInteger();
                                        } else if (v.rule == "maxlen") {
                                            ok = value.isString() && (long long)value.asString().size() <= v.param.asInteger();
                                        } else if (v.rule == "min") {
                                            ok = value.asFloat() >= v.param.asFloat();
                                        } else if (v.rule == "max") {
                                            ok = value.asFloat() <= v.param.asFloat();
                                        } else if (v.rule == "email") {
                                            const auto& s = value.isString() ? value.asString() : std::string();
                                            auto at = s.find('@');
                                            ok = (at != std::string::npos && at > 0 && at < s.size()-1 && s.find('.', at) != std::string::npos);
                                        } else if (v.rule == "pattern") {
                                            try { ok = std::regex_match(value.asString(), std::regex(v.param.asString())); } catch (...) { ok = false; }
                                        } else { ok = true; }
                                        if (!ok) {
                                            SYNC_IP();
                                            runtimeError("ValidationError: " + v.message + " (field '" + propName + "')");
                                            RAISE_FAULT();
                                        }
                                    }
                                }

                                Value oldValue;
                                if (klass->behaviors.audited || klass->behaviors.hasCached) {
                                    oldValue = inst->getProperty(propName);
                                }

                                CHECK_VISIBILITY(klass, propName);
                                inst->setProperty(propName, value);

                                if (klass->behaviors.audited) {
                                    AuditEntry e;
                                    e.field     = propName;
                                    e.oldValue  = oldValue;
                                    e.newValue  = value;
                                    e.via       = frame->function->name;
                                    e.timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                                                      std::chrono::system_clock::now().time_since_epoch()).count();
                                    inst->modifyAuditLog([&](auto& log) { log.push_back(std::move(e)); });
                                }

                                if (klass->behaviors.hasCached && inst->getCacheStore()) {
                                    // Was: unconditionally `cr.dirty = true;` for every entry,
                                    // including entries for OTHER arguments of the very method
                                    // that's doing this write. A @cached method that also does
                                    // its own bookkeeping (`self.calls = self.calls + 1`) would
                                    // invalidate its own sibling entries on every call --
                                    // square(5) then square(6) then square(5) again recomputed
                                    // every single time despite unique cache keys per argument,
                                    // because computing square(6) wiped square(5)'s
                                    // already-correct entry as a side effect of its own counter
                                    // update, and vice versa forever. That's a strictly worse
                                    // case of the same "no read-tracking" gap noted above: at
                                    // least skip poisoning the CURRENTLY EXECUTING method's own
                                    // other cache entries when a write happens from inside it --
                                    // its own in-flight computation is about to freshly overwrite
                                    // its own key regardless (via STORE_CACHED_RESULT right
                                    // after), and this write can't invalidate a fact this exact
                                    // method already knows for OTHER arguments any more than
                                    // uninstrumented code could. Any write from OUTSIDE this
                                    // method, or from a different method, still conservatively
                                    // invalidates everything as before.
                                    bool writeIsFromOwnCachedMethod =
                                        frame->function->isMethod &&
                                        frame->function->hasCached &&
                                        frame->slots[0].isInstance() &&
                                        frame->slots[0].asInstance() == inst;
                                    const std::string& currentMethodName = frame->function->name;
                                    inst->modifyCacheStore([&](auto& cache) {
                                        for (auto& [cacheKey, cr] : cache) {
                                            if (writeIsFromOwnCachedMethod &&
                                                (cacheKey == currentMethodName ||
                                                 (cacheKey.size() > currentMethodName.size() &&
                                                  cacheKey.compare(0, currentMethodName.size(), currentMethodName) == 0 &&
                                                  cacheKey[currentMethodName.size()] == '\x1f'))) {
                                                continue;
                                            }
                                            (void)propName;
                                            cr.dirty = true;
                                        }
                                    });
                                }

                                *stackTop++ = value;
                            }
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(RATELIMIT_CHECK) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        const std::string& taskName = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        // Stack: [key_string, count, per_string]
                        Value perVal   = *(--stackTop);
                        Value countVal = *(--stackTop);
                        Value keyVal   = *(--stackTop);
                        std::string key   = taskName + ":" + keyVal.toString();
                        long long maxCnt  = countVal.isInteger() ? countVal.asInteger() : (long long)countVal.asFloat();
                        std::string per   = perVal.toString();
                        long long windowMs = 60000LL;
                        if (per == "second") windowMs = 1000LL;
                        else if (per == "minute") windowMs = 60000LL;
                        else if (per == "hour") windowMs = 3600000LL;
                        else if (per == "day") windowMs = 86400000LL;
                        long long now = std::chrono::duration_cast<std::chrono::milliseconds>(
                                            std::chrono::system_clock::now().time_since_epoch()).count();
                        std::unique_lock<std::shared_mutex> lk(globalEnv->registryMutex);
                        auto& win = globalEnv->rateLimiterRegistry[key];
                        while (!win.empty() && now - win.front() > windowMs) win.pop_front();
                        if ((long long)win.size() >= maxCnt) {
                            long long waitMs = windowMs - (now - win.front());
                            lk.unlock();
                            SYNC_IP();
                            // Was runtimeError(...) -- sets pendingException to a bare
                            // string, so `catch e { e.message }` fails with "cannot read
                            // property 'message' of a string value" even though
                            // RateLimitError is now a registered builtin class. Every
                            // other builtin error (RecursionError, TypeError, KeyError,
                            // ...) is a proper exception instance via throwException();
                            // match that here.
                            throwException("RateLimitError",
                                "rate limit exceeded for '" + taskName + "'. Retry in " + std::to_string(waitMs) + "ms");
                            RAISE_FAULT();
                        }
                        win.push_back(now);

                        // Fix 1.3: Prevent unbounded growth by periodically sweeping empty or stale entries
                        static int rateLimitSweepCounter = 0;
                        if (++rateLimitSweepCounter > 1000) {
                            rateLimitSweepCounter = 0;
                            for (auto it = globalEnv->rateLimiterRegistry.begin(); it != globalEnv->rateLimiterRegistry.end(); ) {
                                if (it->second.empty() || now - it->second.back() > 86400000LL) {
                                    it = globalEnv->rateLimiterRegistry.erase(it);
                                } else {
                                    ++it;
                                }
                            }
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(GET_CACHED_RESULT) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        const std::string& methodName = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        Value self = frame->slots[0]; // self is first slot
                        // The cache key must include the call's arguments, not
                        // just the method name -- otherwise ANY cached method
                        // that takes parameters returns whatever the FIRST call
                        // computed for every later call regardless of its
                        // arguments (square(5) then square(6) both returned
                        // square(5)'s result). Every existing @cached test only
                        // ever used zero-argument methods, which is why this
                        // went unnoticed.
                        //
                        // paramNames[i] corresponds directly to frame->slots[i]
                        // -- but for a method, "self" is prepended to params at
                        // compile time (see the model-compiling code that builds
                        // methodTask), so paramNames[0] == "self" and the real,
                        // user-facing parameters start at paramNames[1]/slots[1].
                        // Starting the loop at 0 double-counted self (already
                        // read above) and walked into whatever the method body
                        // happened to leave in that slot as a temp -- different
                        // at GET time (start of call, nil) vs STORE time (end of
                        // call, leftover expression garbage), so the "cache key"
                        // was different every time and nothing ever hit.
                        std::string cacheKey = methodName;
                        size_t totalParams = frame->function->paramNames.size();
                        size_t firstRealParam = frame->function->isMethod ? 1 : 0;
                        for (size_t i = firstRealParam; i < totalParams; ++i) {
                            cacheKey += '\x1f'; // unit separator -- won't appear in normal arg text
                            cacheKey += frame->slots[i].toString();
                        }
                        if (self.isInstance()) {
                            auto inst = self.asInstance();
                            if (inst->getCacheStore()) {
                                auto it = inst->getCacheStore()->find(cacheKey);
                                if (it != inst->getCacheStore()->end() && !it->second.dirty) {
                                    *stackTop++ = it->second.result;
                                } else {
                                    *stackTop++ = Value(); // nil = cache miss
                                }
                            } else {
                                *stackTop++ = Value(); // nil = cache miss
                            }
                        } else {
                            *stackTop++ = Value(); // nil = cache miss
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(STORE_CACHED_RESULT) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        const std::string& methodName = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        Value result = *(stackTop - 1); // peek, don't pop
                        Value self = frame->slots[0];
                        // Must match the key GET_CACHED_RESULT computes above.
                        std::string cacheKey = methodName;
                        size_t totalParams = frame->function->paramNames.size();
                        size_t firstRealParam = frame->function->isMethod ? 1 : 0;
                        for (size_t i = firstRealParam; i < totalParams; ++i) {
                            cacheKey += '\x1f';
                            cacheKey += frame->slots[i].toString();
                        }
                        if (self.isInstance()) {
                            auto inst = self.asInstance();
                            inst->modifyCacheStore([&](auto& cache) {
                                auto& cr = cache[cacheKey];
                                cr.result = result;
                                cr.dirty  = false;
                            });
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(POP)  { --stackTop; *stackTop = Value(); } DISPATCH();
                CASE_CODE(DUP)  *stackTop = *(stackTop - 1); stackTop++; DISPATCH();
                CASE_CODE(DUP2) {
                    {
                        Value b = *(stackTop - 1), a = *(stackTop - 2); 
                        *stackTop++ = a; *stackTop++ = b;
                    }
                    DISPATCH(); 
                }

                CASE_CODE(LOAD_NIL)   *stackTop++ = Value(); DISPATCH();
                CASE_CODE(LOAD_TRUE)  *stackTop++ = Value(true); DISPATCH();
                CASE_CODE(LOAD_FALSE) *stackTop++ = Value(false); DISPATCH();
                CASE_CODE(LOAD_ZERO)  *stackTop++ = Value(0LL); DISPATCH();
                CASE_CODE(LOAD_ONE)   *stackTop++ = Value(1LL); DISPATCH();
                CASE_CODE(LOAD_EMPTY_STR) *stackTop++ = Value(""); DISPATCH();

                CASE_CODE(INC_LOCAL) {
                    Value& v = frame->slots[READ_BYTE()];
                    if (__builtin_expect(v.isInteger(), 1)) { // INTEGER fast path
                        v = Value(wrapAdd(v.asIntegerUnsafe(), 1LL));
                    } else if (v.isFloat()) { // NUMBER (double)
                        v = Value(v.asFloatUnsafe() + 1.0);
                    } else {
                        v = Value(v.asNumber() + 1.0);
                    }
                    DISPATCH();
                }
                CASE_CODE(DEC_LOCAL) {
                    Value& v = frame->slots[READ_BYTE()];
                    if (__builtin_expect(v.isInteger(), 1)) { // INTEGER fast path
                        v = Value(wrapSub(v.asIntegerUnsafe(), 1LL));
                    } else if (v.isFloat()) { // NUMBER (double)
                        v = Value(v.asFloatUnsafe() - 1.0);
                    } else {
                        v = Value(v.asNumber() - 1.0);
                    }
                    DISPATCH();
                }

                CASE_CODE(NEGATE) {
                    {
                        Value& v = stackTop[-1];
                        if (v.isInteger()) {
                            v = Value(wrapNeg(v.asInteger()));
                        } else if (v.isFloat()) {
                            v = Value(-v.asFloat());
                        } else if (v.isInstance()) {
                            bool handled = false;
                            {
                                Value method = v.asInstance()->getProperty("neg");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    stackTop[-1] = Value(std::make_shared<EZBoundMethod>(v, method));
                                    if (!dispatchCall(stackTop[-1], 0)) return;
                                    handled = true;
                                }
                            }
                            if (handled) {
                                LOAD_FRAME();
                                DISPATCH();
                            }
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doNegate); stackTop = this->stackTop; LOAD_FRAME();
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doNegate); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(ADD) {
                    {
                        const Value& b = stackTop[-1];
                        const Value& a = stackTop[-2];
                        if (a.isInteger() && b.isInteger()) {
                            // Integer ADD: keep integer semantics expected by library code
                            // (large values wrap — libs like math/collections rely on integer modulo chains).
                            // wrapAdd makes that wrap defined instead of signed-overflow UB.
                            long long res = wrapAdd(a.asInteger(), b.asInteger());
                            stackTop -= 2; *stackTop++ = Value(res);
                        } else if (a.isNumber() && b.isNumber()) {
                            double res = a.asNumber() + b.asNumber();
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isInstance()) {
                            bool handled = false;
                            {
                                Value method = a.asInstance()->getProperty("+");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    stackTop[-2] = Value(std::make_shared<EZBoundMethod>(a, method));
                                    if (!dispatchCall(stackTop[-2], 1)) return;
                                    handled = true;
                                }
                            }
                            if (handled) {
                                LOAD_FRAME();
                                DISPATCH();
                            }
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doAdd); stackTop = this->stackTop; LOAD_FRAME();
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doAdd); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(SUB) {
                    {
                        const Value& b = stackTop[-1];
                        const Value& a = stackTop[-2];
                        if (a.isInteger() && b.isInteger()) {
                            // Integer SUB: keep integer semantics expected by library code
                            // (wrapSub makes the wrap defined instead of signed-overflow UB)
                            long long res = wrapSub(a.asInteger(), b.asInteger());
                            stackTop -= 2; *stackTop++ = Value(res);
                        } else if (a.isNumber() && b.isNumber()) {
                            double res = a.asNumber() - b.asNumber();
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isInstance()) {
                            bool handled = false;
                            {
                                Value method = a.asInstance()->getProperty("-");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    stackTop[-2] = Value(std::make_shared<EZBoundMethod>(a, method));
                                    if (!dispatchCall(stackTop[-2], 1)) return;
                                    handled = true;
                                }
                            }
                            if (handled) {
                                LOAD_FRAME();
                                DISPATCH();
                            }
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doSubtract); stackTop = this->stackTop; LOAD_FRAME();
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doSubtract); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(MUL) {
                    {
                        const Value& b = stackTop[-1];
                        const Value& a = stackTop[-2];
                        if (a.isInteger() && b.isInteger()) {
                            // Integer MUL: keep integer semantics expected by library code
                            // (math lib LCG uses large multiplications followed by % to stay in range).
                            // wrapMul makes that wrap defined instead of signed-overflow UB.
                            long long res = wrapMul(a.asInteger(), b.asInteger());
                            stackTop -= 2; *stackTop++ = Value(res);
                        } else if (a.isNumber() && b.isNumber()) {
                            double res = a.asNumber() * b.asNumber();
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isInstance()) {
                            bool handled = false;
                            {
                                Value method = a.asInstance()->getProperty("*");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    stackTop[-2] = Value(std::make_shared<EZBoundMethod>(a, method));
                                    if (!dispatchCall(stackTop[-2], 1)) return;
                                    handled = true;
                                }
                            }
                            if (handled) {
                                LOAD_FRAME();
                                DISPATCH();
                            }
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doMultiply); stackTop = this->stackTop; LOAD_FRAME();
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doMultiply); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(DIV) {
                    {
                        const Value& b = stackTop[-1];
                        const Value& a = stackTop[-2];
                        if (a.isInteger() && b.isInteger()) {
                            long long al = a.asInteger();
                            long long bl = b.asInteger();
                            if (bl == 0) { SYNC_IP(); throwException("ZeroDivisionError", "division by zero"); RAISE_FAULT(); }
                            
                            if (al == std::numeric_limits<long long>::min() && bl == -1) {
                                double res = static_cast<double>(al) / static_cast<double>(bl);
                                stackTop -= 2;
                                *stackTop = Value(res);
                                stackTop++;
                            } else if (al % bl == 0) {
                                long long res = al / bl;
                                stackTop -= 2;
                                *stackTop = Value(res);
                                stackTop++;
                            } else {
                                double res = static_cast<double>(al) / static_cast<double>(bl);
                                stackTop -= 2;
                                *stackTop = Value(res);
                                stackTop++;
                            }
                        } else if (a.isNumber() && b.isNumber()) {
                            double db = b.asNumber();
                            if (db == 0) { SYNC_IP(); throwException("ZeroDivisionError", "division by zero"); RAISE_FAULT(); }
                            double res = a.asNumber() / db;
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isInstance()) {
                            bool handled = false;
                            {
                                Value method = a.asInstance()->getProperty("/");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    stackTop[-2] = Value(std::make_shared<EZBoundMethod>(a, method));
                                    if (!dispatchCall(stackTop[-2], 1)) return;
                                    handled = true;
                                }
                            }
                            if (handled) {
                                LOAD_FRAME();
                                DISPATCH();
                            }
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doDivide); stackTop = this->stackTop; LOAD_FRAME();
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doDivide); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(MOD) {
                    {
                        const Value& b = stackTop[-1];
                        const Value& a = stackTop[-2];
                        if (a.isInteger() && b.isInteger()) {
                            long long bl = b.asInteger();
                            if (bl == 0) { SYNC_IP(); throwException("ZeroDivisionError", "modulo by zero"); RAISE_FAULT(); }
                            long long res = (a.asInteger() == std::numeric_limits<long long>::min() && bl == -1)
                                            ? 0LL : (a.asInteger() % bl);
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doModulo); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(POW) { SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doPower); stackTop = this->stackTop; LOAD_FRAME(); DISPATCH(); }
                CASE_CODE(BIT_AND)    { SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doBitwiseAnd); stackTop = this->stackTop; LOAD_FRAME(); DISPATCH(); }
                CASE_CODE(BIT_OR)     { SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doBitwiseOr); stackTop = this->stackTop; LOAD_FRAME(); DISPATCH(); }
                CASE_CODE(BIT_XOR)    { SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doBitwiseXor); stackTop = this->stackTop; LOAD_FRAME(); DISPATCH(); }
                CASE_CODE(BIT_NOT)    { SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doBitwiseNot); stackTop = this->stackTop; LOAD_FRAME(); DISPATCH(); }
                CASE_CODE(SHIFT_LEFT) { SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doShiftLeft); stackTop = this->stackTop; LOAD_FRAME(); DISPATCH(); }
                CASE_CODE(SHIFT_RIGHT){ SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doShiftRight); stackTop = this->stackTop; LOAD_FRAME(); DISPATCH(); }

                CASE_CODE(EQUAL) {
                    {
                        const Value& b = stackTop[-1];
                        const Value& a = stackTop[-2];
                        if (a.isInteger() && b.isInteger()) {
                            bool res = (a.asInteger() == b.asInteger());
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isFloat() && b.isFloat()) {
                            bool res = (a.asFloat() == b.asFloat());
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isBool() && b.isBool()) {
                            bool res = (a.asBool() == b.asBool());
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isNil() && b.isNil()) {
                            stackTop -= 2;
                            *stackTop = Value(true);
                            stackTop++;
                        } else if (a.isInstance()) {
                            bool handled = false;
                            {
                                Value method = a.asInstance()->getProperty("==");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    stackTop[-2] = Value(std::make_shared<EZBoundMethod>(a, method));
                                    if (!dispatchCall(stackTop[-2], 1)) return;
                                    handled = true;
                                }
                            }
                            if (handled) {
                                LOAD_FRAME();
                                DISPATCH();
                            }
                            SYNC_IP(); this->stackTop = stackTop; doEqual(); stackTop = this->stackTop; LOAD_FRAME();
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; doEqual(); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(NOT_EQUAL) {
                    {
                        const Value& b = stackTop[-1];
                        const Value& a = stackTop[-2];
                        if (a.isInteger() && b.isInteger()) {
                            bool res = (a.asInteger() != b.asInteger());
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isFloat() && b.isFloat()) {
                            bool res = (a.asFloat() != b.asFloat());
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isBool() && b.isBool()) {
                            bool res = (a.asBool() != b.asBool());
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isNil() && b.isNil()) {
                            stackTop -= 2;
                            *stackTop = Value(false);
                            stackTop++;
                        } else if (a.isInstance()) {
                            bool handled = false;
                            {
                                Value method = a.asInstance()->getProperty("!=");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    stackTop[-2] = Value(std::make_shared<EZBoundMethod>(a, method));
                                    if (!dispatchCall(stackTop[-2], 1)) return;
                                    handled = true;
                                }
                            }
                            if (handled) {
                                LOAD_FRAME();
                                DISPATCH();
                            }
                            SYNC_IP(); this->stackTop = stackTop; doNotEqual(); stackTop = this->stackTop; LOAD_FRAME();
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; doNotEqual(); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(LESS) {
                    {
                        const Value& b = stackTop[-1];
                        const Value& a = stackTop[-2];
                        if (a.isInteger() && b.isInteger()) {
                            bool res = a.asInteger() < b.asInteger();
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isNumber() && b.isNumber()) {
                            bool res = a.asNumber() < b.asNumber();
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isInstance()) {
                            bool handled = false;
                            {
                                Value method = a.asInstance()->getProperty("<");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    stackTop[-2] = Value(std::make_shared<EZBoundMethod>(a, method));
                                    if (!dispatchCall(stackTop[-2], 1)) return;
                                    handled = true;
                                }
                            }
                            if (handled) {
                                LOAD_FRAME();
                                DISPATCH();
                            }
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doLess); stackTop = this->stackTop; LOAD_FRAME();
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doLess); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(LESS_EQ) {
                    {
                        const Value& b = stackTop[-1];
                        const Value& a = stackTop[-2];
                        if (a.isInteger() && b.isInteger()) {
                            bool res = a.asInteger() <= b.asInteger();
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isNumber() && b.isNumber()) {
                            bool res = a.asNumber() <= b.asNumber();
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isInstance()) {
                            bool handled = false;
                            {
                                Value method = a.asInstance()->getProperty("<=");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    stackTop[-2] = Value(std::make_shared<EZBoundMethod>(a, method));
                                    if (!dispatchCall(stackTop[-2], 1)) return;
                                    handled = true;
                                }
                            }
                            if (handled) {
                                LOAD_FRAME();
                                DISPATCH();
                            }
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doLessEq); stackTop = this->stackTop; LOAD_FRAME();
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doLessEq); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(GREATER) {
                    {
                        const Value& b = stackTop[-1];
                        const Value& a = stackTop[-2];
                        if (a.isInteger() && b.isInteger()) {
                            bool res = a.asInteger() > b.asInteger();
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isNumber() && b.isNumber()) {
                            bool res = a.asNumber() > b.asNumber();
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isInstance()) {
                            bool handled = false;
                            {
                                Value method = a.asInstance()->getProperty(">");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    stackTop[-2] = Value(std::make_shared<EZBoundMethod>(a, method));
                                    if (!dispatchCall(stackTop[-2], 1)) return;
                                    handled = true;
                                }
                            }
                            if (handled) {
                                LOAD_FRAME();
                                DISPATCH();
                            }
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doGreater); stackTop = this->stackTop; LOAD_FRAME();
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doGreater); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(GREATER_EQ) {
                    {
                        const Value& b = stackTop[-1];
                        const Value& a = stackTop[-2];
                        if (a.isInteger() && b.isInteger()) {
                            bool res = a.asInteger() >= b.asInteger();
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isNumber() && b.isNumber()) {
                            bool res = a.asNumber() >= b.asNumber();
                            stackTop -= 2;
                            *stackTop = Value(res);
                            stackTop++;
                        } else if (a.isInstance()) {
                            bool handled = false;
                            {
                                Value method = a.asInstance()->getProperty(">=");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    stackTop[-2] = Value(std::make_shared<EZBoundMethod>(a, method));
                                    if (!dispatchCall(stackTop[-2], 1)) return;
                                    handled = true;
                                }
                            }
                            if (handled) {
                                LOAD_FRAME();
                                DISPATCH();
                            }
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doGreaterEq); stackTop = this->stackTop; LOAD_FRAME();
                        } else {
                            SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doGreaterEq); stackTop = this->stackTop; LOAD_FRAME();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(NOT)        { SYNC_IP(); this->stackTop = stackTop; doNot(); stackTop = this->stackTop; LOAD_FRAME(); DISPATCH(); }

                CASE_CODE(JUMP)           ip += READ_INT(); DISPATCH();
                CASE_CODE(JUMP_IF_FALSE) {
                    {
                        uint32_t o = READ_INT(); 
                        const Value& v = *(--stackTop);
                        bool truthy;
                        if (v.isBool()) truthy = v.asBool();
                        else if (v.isNil()) truthy = false;
                        else truthy = v.isTruthy();
                        if (!truthy) ip += o;
                    }
                    DISPATCH(); 
                }
                CASE_CODE(JUMP_IF_TRUE) {
                    {
                        uint32_t o = READ_INT(); 
                        const Value& v = *(--stackTop);
                        bool truthy;
                        if (v.isBool()) truthy = v.asBool();
                        else if (v.isNil()) truthy = false;
                        else truthy = v.isTruthy();
                        if (truthy) ip += o;
                    }
                    DISPATCH(); 
                }
                CASE_CODE(JUMP_IF_NIL) {
                    {
                        uint32_t o = READ_INT(); 
                        const Value& v = *(--stackTop);
                        if (v.isNil()) ip += o;
                    }
                    DISPATCH(); 
                }
                CASE_CODE(JUMP_IF_NOT_NIL) {
                    {
                        uint32_t o = READ_INT(); 
                        const Value& v = *(--stackTop);
                        if (!v.isNil()) ip += o;
                    }
                    DISPATCH(); 
                }
                CASE_CODE(LOOP) {
                    ip -= READ_INT();
                    // Safepoint poll. Every loop and every recursive call goes
                    // through a backward jump, so a thread running EZ code is
                    // never far from one -- which is what lets the collector
                    // stop the world instead of skipping collection entirely
                    // whenever a spawn() worker is alive.
                    //
                    // The check is one relaxed atomic load; only when a
                    // collection is actually pending do we pay for flushing the
                    // frame, and that path then blocks anyway.
                    if (__builtin_expect(CycleCollector::instance().safepointPending(), 0)) {
                        SYNC_IP();      // leave the frame describing where we are
                        CycleCollector::instance().pollSafepoint();
                        LOAD_FRAME();
                    }
                    DISPATCH();
                }

                CASE_CODE(CALL) {
                    bool handled = false;
                    {
                        uint8_t argCount = READ_BYTE();
                        Value callee = *(stackTop - argCount - 1);
                        
                        if (callee.isNativeFunction() && callee.asNativeFunction()->name == "str" && argCount == 1) {
                            Value arg = *(stackTop - 1);
                            if (arg.isInstance()) {
                                auto inst = arg.asInstance();
                                Value method = inst->getProperty("toString");
                                if (method.isCallable()) {
                                    SYNC_IP();
                                    this->stackTop = stackTop;
                                    // Must go through callFunction(), not the
                                    // dispatchCall()+handled=true+"let it fall
                                    // through to DISPATCH()" pattern this used to
                                    // use. That pattern happens to produce the
                                    // right-looking output when the str() call is
                                    // the very last thing evaluated before a
                                    // PRINT_STR/RETURN/etc., because RETURN's normal
                                    // frame-pop then resumes at the right place by
                                    // coincidence -- but str(x) embedded deeper in a
                                    // larger expression, e.g. "A:" + str(cat) + ":B",
                                    // left a stray "<bound method>" fragment glued
                                    // into the result, because the surrounding ADD
                                    // chain's own bytecode reads stack state at a
                                    // point that doesn't line up with when the
                                    // callee's RETURN actually lands. callFunction()
                                    // runs the call to full completion synchronously
                                    // before this opcode's handler ever returns, so
                                    // there's no "resume later" continuation to get
                                    // out of sync with whatever bytecode follows.
                                    Value result = inst->hasProperty("toString")
                                        ? callFunction(method, {})
                                        : callFunction(method, {arg});
                                    LOAD_FRAME();
                                    stackTop = this->stackTop;
                                    stackTop -= 2; // drop [str_fn, arg]
                                    *stackTop++ = Value(result.toString());
                                    this->stackTop = stackTop;
                                    handled = true;
                                }
                            }
                        }

                        if (!handled) {
                            SYNC_IP();
                            this->stackTop = stackTop;

                            // ── __call__ magic method ──────────────────────────────────────────────
                            // If the callee is an instance that defines a __call__ method, invoke it
                            // transparently.  This enables Python-ctypes-style callable objects:
                            //   lib.add.argtypes = [c_int, c_int]
                            //   result = lib.add(10, 20)   ← lib.add is a Function instance
                            // The bound method receives `self` as its first argument (slot 0) via the
                            // normal BoundMethod path, so no special arity adjustment is needed here.
                            if (!handled && callee.isInstance()) {
                                Value callMethod = callee.asInstance()->getProperty("__call__");
                                if (callMethod.isCallable()) {
                                    // Replace the callee slot on the stack with a BoundMethod so that
                                    // dispatchCall inserts `self` automatically.
                                    Value bound = Value(std::make_shared<EZBoundMethod>(callee, callMethod));
                                    *(stackTop - argCount - 1) = bound;
                                    if (dispatchCall(bound, argCount, false, ip)) {
                                        LOAD_FRAME();
                                    } else {
                                        REFRESH_FRAME();
                                    }
                                    stackTop = this->stackTop;
                                    handled = true;
                                }
                            }

                            if (!handled) {
                                if (dispatchCall(callee, argCount, false, ip)) {
                                    LOAD_FRAME();
                                } else {
                                    REFRESH_FRAME();
                                }
                                stackTop = this->stackTop;
                            }
                        }

                    }
                    DISPATCH();
                }
                
                CASE_CODE(CALL_KW) {
                    tailCallKw = false;
                    goto call_kw_handler;
                }

                CASE_CODE(TAIL_CALL_KW) {
                    tailCallKw = true;
                    goto call_kw_handler;
                }

                call_kw_handler: {
                    bool handled = false;
                    {
                        uint8_t posCount = READ_BYTE();
                        Value kwargs = *(--stackTop); // Pop kwargs dictionary
                        Value callee = *(stackTop - posCount - 1);
                        
                        uint8_t totalArity = posCount;
                        
                        if (callee.isNativeFunction()) {
                            // Can't map, just append kwargs as last positional arg
                            *stackTop++ = kwargs;
                            totalArity = posCount + 1;
                        } else {
                            size_t paramOffset = 0;
                            Value target = callee;
                            if (target.isClass()) {
                                auto klass = target.asClass();
                                if (klass->methods.count("init")) target = klass->methods["init"];
                                else target = Value();
                                paramOffset = 1;
                            } else if (target.isBoundMethod()) {
                                target = target.asBoundMethod()->method;
                                paramOffset = 1;
                            } else if (target.isSuper()) {
                                auto super_val = target.asSuper();
                                if (super_val->parentKlass->methods.count("init")) target = super_val->parentKlass->methods.at("init");
                                else target = Value();
                                paramOffset = 1;
                            }
                            
                            std::vector<std::string> paramNames;
                            bool isVariadicTarget = false;
                            if (target.isFunction()) {
                                auto function = target.asFunction();
                                paramNames = function->params;
                                isVariadicTarget = function->isVariadic;
                            } else if (target.isClosure()) {
                                auto function = target.asClosure()->function;
                                paramNames = function->paramNames;
                                isVariadicTarget = function->isVariadic;
                            }
                            
                            // Check if the target actually has parameters and if paramOffset is valid
                            if (paramOffset > 0 && (paramNames.empty() || paramNames[0] != "self")) {
                                paramOffset = 0; // fallback if it doesn't have 'self'
                            }
                            
                            size_t parameterEnd = paramNames.size();
                            if (isVariadicTarget && parameterEnd > 0) --parameterEnd;
                            size_t expectedCallerParams = parameterEnd > paramOffset ? parameterEnd - paramOffset : 0;
                            
                            if (expectedCallerParams > posCount) {
                                auto dict = kwargs.asDictionaryPtr();
                                
                                std::vector<Value> posArgs(stackTop - posCount, stackTop);
                                stackTop -= posCount;
                                
                                for (size_t i = paramOffset; i < parameterEnd; ++i) {
                                    size_t callerArgIdx = i - paramOffset;
                                    if (callerArgIdx < posArgs.size()) {
                                        *stackTop++ = posArgs[callerArgIdx];
                                    } else {
                                        // Was: find() on a TEMPORARY getMapCopy(), compared
                                        // against end() of a second temporary, then
                                        // dereferenced (it->second / it->first) after both
                                        // had been destroyed -- undefined behaviour, and two
                                        // O(n) map copies per parameter. Now one locked pass
                                        // that finds, extracts and erases atomically.
                                        bool  found = false;
                                        Value kwVal;
                                        dict->modifyMap([&](auto& m) {
                                            auto mit = m.find(paramNames[i]);
                                            if (mit != m.end()) {
                                                found = true;
                                                kwVal = mit->second;
                                                m.erase(mit);
                                            }
                                        });
                                        // Missing args fall through to defaults.
                                        *stackTop++ = found ? kwVal : Value();
                                    }
                                }

                                std::string unexpected;
                                dict->readMap([&](const auto& m) {
                                    if (!m.empty()) unexpected = m.begin()->first;
                                });
                                if (!unexpected.empty()) {
                                    SYNC_IP();
                                    runtimeError("Unexpected keyword argument '" + unexpected + "'");
                                    RAISE_FAULT();
                                }
                                totalArity = expectedCallerParams;
                            } else {
                                if (!kwargs.asDictionaryPtr()->empty()) {
                                    SYNC_IP();
                                    runtimeError("Unexpected keyword argument");
                                    RAISE_FAULT();
                                }
                            }
                        }
                        
                        if (!handled) {
                            if (tailCallKw) {
                                Value* argsStart = stackTop - totalArity;
                                std::vector<Value> args(argsStart, stackTop);
                                if (reuseSelfTailCall(callee, args.data(), args.size())) {
                                    goto tail_call_restart;
                                }
                            }
                            SYNC_IP();
                            this->stackTop = stackTop;
                            if (dispatchCall(callee, totalArity, false, ip)) {
                                LOAD_FRAME();
                            } else {
                                REFRESH_FRAME();
                            }
                            stackTop = this->stackTop;
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(TAIL_CALL) {
                    {
                        uint8_t argCount = READ_BYTE();
                        Value* callBase = stackTop - argCount - 1;
                        Value callee = *callBase;
                        if (reuseSelfTailCall(callee, callBase + 1, argCount)) goto tail_call_restart;

                        SYNC_IP();
                        this->stackTop = stackTop;
                        if (dispatchCall(callee, argCount, false, ip)) {
                            LOAD_FRAME();
                        } else {
                            REFRESH_FRAME();
                        }
                        stackTop = this->stackTop;
                    }
                    DISPATCH();
                }

                CASE_CODE(TAIL_CALL_SPREAD) {
                    {
                        Value* callBase = stackTop - 2;
                        Value callee = *callBase;
                        Value argsValue = *(callBase + 1);
                        if (!argsValue.isArray() && !argsValue.isTuple()) {
                            SYNC_IP();
                            runtimeError("TAIL_CALL_SPREAD requires an array or tuple of arguments");
                            RAISE_FAULT();
                        }

                        std::vector<Value> args;
                        if (argsValue.isArray()) {
                            args = argsValue.asArray().getElementsCopy();
                        } else {
                            const auto& tuple = argsValue.asTuple();
                            args.reserve(tuple.size());
                            for (size_t i = 0; i < tuple.size(); ++i) args.push_back(tuple[i]);
                        }

                        if (reuseSelfTailCall(callee, args.data(), args.size())) goto tail_call_restart;
                        if (args.size() > 255) {
                            SYNC_IP();
                            runtimeError("Too many arguments in spread call (max 255)");
                            RAISE_FAULT();
                        }

                        Value* oldTop = stackTop;
                        clearStackSlots(callBase + 1, oldTop);
                        stackTop = callBase + 1;
                        for (const auto& arg : args) *stackTop++ = arg;

                        SYNC_IP();
                        this->stackTop = stackTop;
                        if (dispatchCall(callee, static_cast<uint8_t>(args.size()), false, ip)) {
                            LOAD_FRAME();
                        } else {
                            REFRESH_FRAME();
                        }
                        stackTop = this->stackTop;
                    }
                    DISPATCH();
                }

                tail_call_restart:
                DISPATCH();

                CASE_CODE(RETURN) {
                    {
                        Value* oldTop = stackTop;                 // top before popping the result
                        Value result = std::move(*(--stackTop));
                        SYNC_IP();
                        Value* targetSlots = frame->slots;
                        closeUpvalues(targetSlots);

                        // Drop any try blocks owned by the frame we are leaving.
                        //
                        // `give` from inside a try block jumps straight here and
                        // never executes TRY_END, so without this the TryBlock
                        // outlives its frame. The next throw then unwound into a
                        // DEAD frame -- ip pointing into a returned function's
                        // chunk, stackTop into abandoned slots -- which did not
                        // merely crash: it swallowed the exception. A script
                        // ending in an uncaught `throw` re-entered the dead
                        // handler and exited 0, reporting success for a program
                        // that had died.
                        //
                        // frames.size()-1 is the index of the frame being popped;
                        // anything at or above it is going away with it.
                        size_t returningFrame = frames.size() - 1;
                        while (!tryStack.empty() && tryStack.back().frameIdx >= returningFrame) {
                            tryStack.pop_back();
                        }

                        frameUpvalues.pop_back();
                        frames.pop_back();

                        if (frames.empty() || frames.size() < startingFrameCount) {
                            this->stackTop = targetSlots - 1;
                            *(this->stackTop) = result;
                            this->stackTop++;
                            // Release the returning frame's abandoned slots so they
                            // don't keep dead objects alive / defeat the GC.
                            clearStackSlots(this->stackTop, oldTop);
                            return;
                        }

                        LOAD_FRAME();
                        stackTop = targetSlots - 1; // Replace callee with result
                        *stackTop++ = result;
                        // Release the returning frame's abandoned local/temporary
                        // slots [stackTop, oldTop).
                        clearStackSlots(stackTop, oldTop);
                    }
                    DISPATCH();
                }

                CASE_CODE(CLOSE_UPVALUE) {
                    uint8_t slot = READ_BYTE();
                    this->stackTop = stackTop;
                    closeUpvalues(frame->slots + slot);
                    stackTop = this->stackTop;
                    DISPATCH();
                }

                CASE_CODE(MAKE_ARRAY) {
                    {
                        const uint8_t count = READ_BYTE();
                        Value* oldTop = stackTop;
                        Value array = Value::makeArray();
                        if (count != 0) {
                            // The inputs are consumed by MAKE_ARRAY. Transfer them
                            // directly from the stack into the tracked array.
                            stackTop -= count;
                            array.asArray().modifyElements([&](auto& elements) {
                                elements.assign(std::make_move_iterator(stackTop),
                                                std::make_move_iterator(oldTop));
                            });
                        }
                        *stackTop++ = std::move(array);
                        // Clear the vacated element source slots (pop-N/push-1).
                        clearStackSlots(stackTop, oldTop);
                    }
                    DISPATCH();
                }

                CASE_CODE(BUILD_TUPLE) {
                    {
                        uint8_t count = READ_BYTE();
                        Value* oldTop = stackTop;
                        std::vector<Value> el(count);
                        for (int i = count - 1; i >= 0; i--) el[i] = *(--stackTop);
                        *stackTop++ = Value::makeTuple(el);
                        clearStackSlots(stackTop, oldTop);
                    }
                    DISPATCH();
                }

                CASE_CODE(MAKE_DICT) {
                    {
                        uint8_t pairs = READ_BYTE();
                        Value* oldTop = stackTop;
                        Value dict = Value::makeDictionary();
                        auto dictPtr = dict.asDictionaryPtr();
                        dictPtr->modifyMap([&](auto& m) {
                            m.reserve(m.size() + pairs);
                            for (int i = 0; i < pairs; i++) {
                                Value val = *(--stackTop);
                                Value key = *(--stackTop);
                                m[key.toString()] = val;
                            }
                        });
                        *stackTop++ = dict;
                        // Clear the vacated key/value source slots (pop-2N/push-1).
                        clearStackSlots(stackTop, oldTop);
                    }
                    DISPATCH();
                }

                CASE_CODE(INDEX_GET)  { SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doIndexGet); stackTop = this->stackTop; DISPATCH(); }
                CASE_CODE(INDEX_SET)  { SYNC_IP(); this->stackTop = stackTop; guardedHelper(&BytecodeVM::doIndexSet); stackTop = this->stackTop; DISPATCH(); }

                CASE_CODE(ARRAY_APPEND) {
                    {
                        Value val = *(--stackTop);
                        Value arr = *(stackTop - 1);
                        if (arr.isArray()) {
                            arr.asArray().push_back(val);
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(ARRAY_EXTEND) {
                    {
                        Value iter = *(--stackTop);
                        Value arr = *(stackTop - 1);
                        if (arr.isArray() && iter.isArray()) {
                            auto& src = iter.asArray();
                            auto& dst = arr.asArray();
                            auto srcCopy = src.getElementsCopy();
                            dst.modifyElements([&](auto& e) {
                                e.reserve(e.size() + srcCopy.size());
                                e.insert(e.end(), srcCopy.begin(), srcCopy.end());
                            });
                        } else if (arr.isArray() && iter.isString()) {
                            auto& dst = arr.asArray();
                            std::string s = iter.asString();
                            dst.modifyElements([&](auto& e) {
                                e.reserve(e.size() + s.size());
                                for (char c : s) {
                                    e.push_back(Value(std::string(1, c)));
                                }
                            });
                        } else if (arr.isArray() && iter.isTuple()) {
                            auto& dst = arr.asArray();
                            const auto& t = iter.asTuple();
                            dst.modifyElements([&](auto& e) {
                                e.reserve(e.size() + t.size());
                                for (size_t i = 0; i < t.size(); ++i) {
                                    e.push_back(t[i]);
                                }
                            });
                        } else {
                            SYNC_IP();
                            runtimeError("Cannot spread non-iterable value");
                            RAISE_FAULT();
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(CALL_SPREAD) {
                    {
                        Value argsArray = *(--stackTop);
                        Value callee = *(stackTop - 1);
                        if (!argsArray.isArray() && !argsArray.isTuple()) {
                            SYNC_IP();
                            runtimeError("CALL_SPREAD requires an array or tuple of arguments");
                            RAISE_FAULT();
                        }
                        std::vector<Value> argsCopy;
                        if (argsArray.isArray()) {
                            argsCopy = argsArray.asArray().getElementsCopy();
                        } else {
                            const auto& t = argsArray.asTuple();
                            argsCopy.reserve(t.size());
                            for (size_t i = 0; i < t.size(); ++i) {
                                argsCopy.push_back(t[i]);
                            }
                        }
                        int argc = static_cast<int>(argsCopy.size());
                        
                        // Recalculate callee after popping argsArray
                        callee = *(stackTop - 1);
                        
                        // Push all arguments to the stack
                        for (const Value& arg : argsCopy) {
                            *stackTop++ = arg;
                        }
                        
                        // Dispatch the call normally
                        SYNC_IP();
                        if (dispatchCall(callee, argc, false, ip)) {
                            LOAD_FRAME();
                        } else {
                            REFRESH_FRAME();
                        }
                        stackTop = this->stackTop;
                    }
                    DISPATCH();
                }

                CASE_CODE(NEW_INSTANCE) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        uint8_t argc = READ_BYTE();
                        const std::string& className = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        Value classVal = globalEnv->get(className, frame->line);
                        if (!classVal.isClass()) {
                            SYNC_IP();
                            runtimeError("'" + className + "' is not a model");
                            this->stackTop = stackTop;
                            return;
                        }
                        std::vector<Value> args(argc);
                        for (int i = argc - 1; i >= 0; i--) args[i] = *(--stackTop);
                        
                        SYNC_IP();
                        this->stackTop = stackTop;
                        Value inst = instantiate(classVal.asClass(), args, frame->line, frame->functionName());
                        LOAD_FRAME();
                        stackTop = this->stackTop;
                        *stackTop++ = inst;
                    }
                    DISPATCH();
                }

                CASE_CODE(SUPER) {
                    {
                        Value parent = *(--stackTop), inst = *(--stackTop);
                        if (!inst.isInstance() || !parent.isClass()) {
                            SYNC_IP();
                            runtimeError("'super' must be used with model instance");
                            this->stackTop = stackTop;
                            return;
                        }
                        *stackTop++ = Value::makeSuper(inst.asInstance(), parent.asClass());
                    }
                    DISPATCH();
                }
                
                CASE_CODE(SUPER_CALL) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        uint8_t argCount = READ_BYTE();
                        const std::string& method = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        Value superVal = *(--stackTop); 
                        if (!superVal.isSuper()) {
                            SYNC_IP();
                            runtimeError("SUPER_CALL expects super object");
                            this->stackTop = stackTop;
                            return;
                        }
                        auto super = superVal.asSuper();
                        Value m = Value();
                        auto currentClass = super->parentKlass;
                        while (currentClass) {
                            if (currentClass->methods.count(method)) {
                                m = currentClass->methods[method];
                                break;
                            }
                            currentClass = currentClass->parent;
                        }
                        if (m.isNil()) {
                            SYNC_IP();
                            throwException("AttributeError",
                                "the parent model has no method '" + method + "'");
                            this->stackTop = stackTop;
                            return;
                        }
                        Value rec = Value(super->instance);
                        Value bound = Value(std::make_shared<EZBoundMethod>(rec, m));
                        
                        // Shift args right to make room for bound method
                        push(Value()); 
                        for (int i = 0; i < argCount; i++) {
                            *(stackTop - i - 1) = *(stackTop - i - 2);
                        }
                        *(stackTop - argCount - 1) = bound;
                        
                        SYNC_IP();
                        this->stackTop = stackTop;
                        if (!dispatchCall(m, argCount + 1)) return;
                        LOAD_FRAME();
                        stackTop = this->stackTop;
                    }
                    DISPATCH();
                }

                CASE_CODE(GET_ITER) {
                    {
                        Value v = *(--stackTop);
                        if (v.isArray() || v.isString() || v.isTuple()) {
                            *stackTop++ = Value::makeArray({v, Value(0LL)});
                        } else if (v.isDictionary()) {
                            std::vector<Value> ks;
                            {
                                auto dictPtr = v.asDictionaryPtr();
                                for (auto& [k, _] : dictPtr->getMapCopy()) ks.push_back(Value(k));
                            }
                            *stackTop++ = Value::makeArray({Value::makeArray(ks), Value(0LL)});
                        } else if (v.isClass()) {
                            std::vector<Value> vals;
                            {
                                auto klass = v.asClass();
                                std::shared_lock<std::shared_mutex> lk(klass->class_mutex);
                                for (auto& [k, val] : klass->staticMembers) {
                                    if (k.length() >= 4 && k[0] == '_' && k[1] == '_' && k[k.length()-1] == '_' && k[k.length()-2] == '_') continue;
                                    vals.push_back(val);
                                }
                            }
                            *stackTop++ = Value::makeArray({Value::makeArray(vals), Value(0LL)});
                        } else {
                            SYNC_IP();
                            throwException("TypeError",
                                "a " + v.typeName() + " value cannot be looped over"
                                "\n  Hint: `get x in y` needs an array, tuple, dictionary, string, range, or enum.");
                            RAISE_FAULT();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(GET_DICT_ITER) {
                    {
                        Value v = *(--stackTop);
                        if (v.isDictionary()) {
                            std::vector<Value> items;
                            {
                                auto dictPtr = v.asDictionaryPtr();
                                for (auto& [k, val] : dictPtr->getMapCopy()) {
                                    items.push_back(Value::makeArray({Value(k), val}));
                                }
                            }
                            *stackTop++ = Value::makeArray({Value::makeArray(items), Value(0LL)});
                        } else if (v.isClass()) {
                            std::vector<Value> items;
                            {
                                auto klass = v.asClass();
                                std::shared_lock<std::shared_mutex> lk(klass->class_mutex);
                                for (auto& [k, val] : klass->staticMembers) {
                                    if (k.length() >= 4 && k[0] == '_' && k[1] == '_' && k[k.length()-1] == '_' && k[k.length()-2] == '_') continue;
                                    items.push_back(Value::makeArray({Value(k), val}));
                                }
                            }
                            *stackTop++ = Value::makeArray({Value::makeArray(items), Value(0LL)});
                        } else {
                            SYNC_IP();
                            throwException("TypeError",
                                "expected a dictionary or enum, got a " + v.typeName() + " value");
                            RAISE_FAULT();
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(ITER_NEXT) {
                    {
                        uint32_t offset = READ_INT();
                        Value& iter = *(stackTop - 1);
                        auto& iArr = iter.asArray();
                        long long idx = iArr[1].asInteger();
                        Value dataVal = iArr[0];
                        
                        bool hasNext = false;
                        Value nextVal;
                        if (dataVal.isArray()) {
                            const auto& data = dataVal.asArray();
                            if (idx < (long long)data.size()) { hasNext = true; nextVal = data[idx]; }
                        } else if (dataVal.isTuple()) {
                            const auto& data = dataVal.asTuple();
                            if (idx < (long long)data.size()) { hasNext = true; nextVal = data[idx]; }
                        } else if (dataVal.isString()) {
                            const auto& data = dataVal.asString();
                            if (idx < (long long)data.size()) { hasNext = true; nextVal = Value(std::string(1, data[idx])); }
                        }
                        
                        if (!hasNext) { --stackTop; ip += offset; }
                        else { 
                            iArr.set(1, Value(idx + 1)); 
                            *(stackTop - 1) = nextVal; 
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(ITER_HAS_NEXT) {
                    {
                        Value& iter = *(stackTop - 1);
                        auto& iArr = iter.asArray();
                        long long idx = iArr[1].asInteger();
                        Value dataVal = iArr[0];
                        
                        bool hasNext = false;
                        if (dataVal.isArray()) {
                            hasNext = idx < (long long)dataVal.asArray().size();
                        } else if (dataVal.isTuple()) {
                            hasNext = idx < (long long)dataVal.asTuple().size();
                        } else if (dataVal.isString()) {
                            hasNext = idx < (long long)dataVal.asString().size();
                        }
                        *stackTop++ = Value(hasNext);
                    }
                    DISPATCH();
                }

                CASE_CODE(MAKE_ITERATOR) {
                    Value value = *(--stackTop);
                    if (value.isArray()) {
                        auto kind = value.asArrayPtr()->isRange()
                            ? EZIterator::Kind::RANGE : EZIterator::Kind::ARRAY;
                        *stackTop++ = Value::makeIterator(std::make_shared<EZIterator>(kind, value));
                    } else if (value.isTuple()) {
                        *stackTop++ = Value::makeIterator(std::make_shared<EZIterator>(EZIterator::Kind::TUPLE, value));
                    } else if (value.isString()) {
                        *stackTop++ = Value::makeIterator(std::make_shared<EZIterator>(EZIterator::Kind::STRING, value));
                    } else if (value.isDictionary()) {
                        *stackTop++ = Value::makeIterator(std::make_shared<EZIterator>(EZIterator::Kind::DICTIONARY_KEYS, value));
                    } else if (value.isClass()) {
                        std::vector<std::pair<std::string, Value>> entries;
                        auto klass = value.asClass();
                        {
                            std::shared_lock<std::shared_mutex> lk(klass->class_mutex);
                            for (const auto& entry : klass->staticMembers) {
                                const auto& name = entry.first;
                                if (name.size() >= 4 && name.rfind("__", 0) == 0 &&
                                    name.compare(name.size() - 2, 2, "__") == 0) continue;
                                entries.push_back(entry);
                            }
                        }
                        auto iterator = std::make_shared<EZIterator>(EZIterator::Kind::CLASS_VALUES, Value());
                        iterator->classEntries = std::move(entries);
                        *stackTop++ = Value::makeIterator(iterator);
                    } else if (value.isIterator()) {
                        value.asIterator()->markShared();  // an existing iterator Value may be shared across tasks
                        *stackTop++ = value;
                    } else if (value.isInstance()) {
                        auto instance = value.asInstance();
                        CHECK_VISIBILITY(instance->klass, std::string("iter"));
                        Value method = instance->getProperty("iter");
                        if (!method.isCallable()) {
                            SYNC_IP();
                            throwException("TypeError", "model '" + instance->klass->name + "' is not iterable: expected iter()");
                            RAISE_FAULT();
                        }
                        if (iteratorMethodIsAsync(method)) {
                            SYNC_IP();
                            throwException("TypeError", "model '" + instance->klass->name +
                                "' declares iter() as async; declare it as a normal task (await is allowed inside)");
                            RAISE_FAULT();
                        }
                        Value callee = method;
                        uint8_t argCount = 0;
                        if (!instance->hasProperty("iter")) {
                            callee = Value(std::make_shared<EZBoundMethod>(value, method));
                            argCount = 0;
                        }
                        *stackTop++ = callee;
                        SYNC_IP();
                        this->stackTop = stackTop;
                        if (dispatchCall(callee, argCount, true, ip)) {
                            LOAD_FRAME();
                        } else {
                            REFRESH_FRAME();
                        }
                        stackTop = this->stackTop;
                    } else {
                        SYNC_IP();
                        throwException("TypeError",
                            "a " + value.typeName() + " value cannot be looped over"
                            "\n  Hint: `get x in y` needs an array, tuple, dictionary, string, range, enum, or model with iter().");
                        RAISE_FAULT();
                    }
                    goto dispatch_start;
                }
                CASE_CODE(MAKE_DICT_ITERATOR) {
                    Value value = *(--stackTop);
                    if (value.isDictionary()) {
                        *stackTop++ = Value::makeIterator(std::make_shared<EZIterator>(EZIterator::Kind::DICTIONARY_ITEMS, value));
                    } else if (value.isClass()) {
                        std::vector<std::pair<std::string, Value>> entries;
                        auto klass = value.asClass();
                        {
                            std::shared_lock<std::shared_mutex> lk(klass->class_mutex);
                            for (const auto& entry : klass->staticMembers) {
                                const auto& name = entry.first;
                                if (name.size() >= 4 && name.rfind("__", 0) == 0 &&
                                    name.compare(name.size() - 2, 2, "__") == 0) continue;
                                entries.push_back(entry);
                            }
                        }
                        auto iterator = std::make_shared<EZIterator>(EZIterator::Kind::CLASS_ITEMS, Value());
                        iterator->classEntries = std::move(entries);
                        *stackTop++ = Value::makeIterator(iterator);
                    } else {
                        SYNC_IP();
                        throwException("TypeError",
                            "expected a dictionary or enum, got a " + value.typeName() + " value");
                        RAISE_FAULT();
                    }
                    goto dispatch_start;
                }
                CASE_CODE(ITER_NEXT_VALUE) {
                    uint32_t exitOffset = READ_INT();
                    Value& top = *(stackTop - 1);
                    // Native iterator: peek by reference (no shared_ptr copies) and finish
                    // with a direct jump. A yielded StopIteration still ends the loop, as
                    // it always has: it is the one value a loop cannot receive.
                    if (auto* iterPtr = std::get_if<Value::IteratorPtr>(&top.m_data)) {
                        Value nextValue;
                        const auto status = (*iterPtr)->next(nextValue);
                        if (status == EZIterator::NextStatus::ITEM && !nextValue.isStopIteration()) {
                            top = std::move(nextValue);
                            ip += 5;  // skip ITER_CHECK_DONE: opcode(1) + offset(4)
                        } else if (status != EZIterator::NextStatus::MODIFIED) {
                            top = Value();
                            --stackTop;
                            ip += exitOffset;
                        } else {
                            SYNC_IP();
                            throwException("RuntimeError", "dictionary changed during iteration");
                            RAISE_FAULT();
                        }
                        goto dispatch_start;
                    }
                    Value value = top;
                    if (value.isInstance()) {
                        auto instance = value.asInstance();
                        CHECK_VISIBILITY(instance->klass, std::string("next"));
                        Value method = instance->getProperty("next");
                        if (!method.isCallable()) {
                            SYNC_IP();
                            throwException("TypeError", "iterator model '" + instance->klass->name + "' must define next()");
                            RAISE_FAULT();
                        }
                        if (iteratorMethodIsAsync(method)) {
                            SYNC_IP();
                            throwException("TypeError", "model '" + instance->klass->name +
                                "' declares next() as async; declare it as a normal task (await is allowed inside)");
                            RAISE_FAULT();
                        }
                        Value callee = method;
                        uint8_t argCount = 0;
                        if (!instance->hasProperty("next")) {
                            callee = Value(std::make_shared<EZBoundMethod>(value, method));
                        }
                        *(stackTop - 1) = callee;
                        SYNC_IP();
                        this->stackTop = stackTop;
                        if (dispatchCall(callee, argCount, true, ip)) {
                            LOAD_FRAME();
                        } else {
                            REFRESH_FRAME();
                        }
                        stackTop = this->stackTop;
                    } else {
                        SYNC_IP();
                        throwException("TypeError", "iter() must return an iterator with next()");
                        RAISE_FAULT();
                    }
                    goto dispatch_start;
                }
                CASE_CODE(ITER_CHECK_DONE) {
                    uint32_t offset = READ_INT();
                    if ((stackTop - 1)->isStopIteration()) {
                        --stackTop;
                        ip += offset;
                    }
                    DISPATCH();
                }
                CASE_CODE(ITER_NORMALIZE) {
                    // Runs once per loop, after MAKE_ITERATOR. For native values it is a
                    // no-op; for a model it validates the result of iter() so a bad
                    // return value is reported at loop entry. iter() may return an
                    // iterator, a model with next(), or a plain array/tuple/string/dict.
                    Value& top = *(stackTop - 1);
                    if (top.isIterator()) {
                        // already a native iterator
                    } else if (top.isArray()) {
                        auto kind = top.asArrayPtr()->isRange()
                            ? EZIterator::Kind::RANGE : EZIterator::Kind::ARRAY;
                        top = Value::makeIterator(std::make_shared<EZIterator>(kind, top));
                    } else if (top.isTuple()) {
                        top = Value::makeIterator(std::make_shared<EZIterator>(EZIterator::Kind::TUPLE, top));
                    } else if (top.isString()) {
                        top = Value::makeIterator(std::make_shared<EZIterator>(EZIterator::Kind::STRING, top));
                    } else if (top.isDictionary()) {
                        top = Value::makeIterator(std::make_shared<EZIterator>(EZIterator::Kind::DICTIONARY_KEYS, top));
                    } else if (top.isInstance()) {
                        auto instance = top.asInstance();
                        if (!instance->getProperty("next").isCallable()) {
                            SYNC_IP();
                            throwException("TypeError", "iterator model '" + instance->klass->name +
                                "' must define next()");
                            RAISE_FAULT();
                        }
                    } else {
                        SYNC_IP();
                        throwException("TypeError",
                            "iter() must return an iterator, array, tuple, string, dictionary or a model with next(), got a " +
                            top.typeName() + " value");
                        RAISE_FAULT();
                    }
                    DISPATCH();
                }
                
                CASE_CODE(TO_STRING) {
                    bool handled = false;
                    {
                        Value v = *(stackTop - 1);
                        if (v.isInstance()) {
                            auto inst = v.asInstance();
                            Value method = inst->getProperty("toString");
                            if (method.isCallable()) {
                                SYNC_IP();
                                this->stackTop = stackTop;
                                // See the long comment on PRINT_STR: this must go
                                // through callFunction(), not dispatchCall() +
                                // LOAD_FRAME() as if the call were synchronous --
                                // dispatchCall() on a bytecode function just
                                // switches frames and returns, it doesn't run the
                                // call to completion. The dispatchCall() version of
                                // this exact code produced "<bound method>" glued
                                // in front of the real result: *(stackTop-1) got
                                // overwritten with the BoundMethod value, DISPATCH()
                                // then executed the callee's bytecode disconnected
                                // from this site, and whatever the callee's `give`
                                // returned landed back on the stack as an ADDITIONAL
                                // value (from wherever the *real* call site for this
                                // frame resumes) rather than replacing the BoundMethod
                                // that was sitting at stackTop-1 -- hence both the
                                // literal "<bound method>" text and the real result
                                // showing up concatenated together.
                                Value result = inst->hasProperty("toString")
                                    ? callFunction(method, {})
                                    : callFunction(method, {v});
                                LOAD_FRAME();
                                stackTop = this->stackTop;
                                *(stackTop - 1) = Value(result.toString());
                                handled = true;
                            }
                        }
                        if (!handled) {
                            *(stackTop - 1) = Value(v.toString());
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(PRINT) {
                    bool handled = false;
                    {
                        // Same dispatch TO_STRING uses (interpolation, string
                        // concat) -- `out obj` used to skip it and always
                        // print the bare "<instance>", so `out e` and `` `{e}` ``
                        // on the same value printed two different things.
                        Value v = *(stackTop - 1);
                        if (v.isInstance()) {
                            auto inst = v.asInstance();
                            Value method = inst->getProperty("toString");
                            if (method.isCallable()) {
                                SYNC_IP();
                                this->stackTop = stackTop;
                                Value bound = inst->hasProperty("toString")
                                    ? method
                                    : Value(std::make_shared<EZBoundMethod>(v, method));
                                *(stackTop - 1) = bound;
                                if (dispatchCall(bound, 0)) {
                                    LOAD_FRAME();
                                } else {
                                    REFRESH_FRAME();
                                }
                                stackTop = this->stackTop;
                                std::cout << (*(--stackTop)).toString() << std::endl;
                                handled = true;
                            }
                        }
                        if (!handled) {
                            std::cout << (*(--stackTop)).toString() << std::endl;
                        }
                    }
                    DISPATCH();
                }
                CASE_CODE(CLOCK) { 
                    auto now = std::chrono::system_clock::now().time_since_epoch();
                    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
                    *stackTop++ = Value(static_cast<long long>(ms));
                    DISPATCH(); 
                }
                CASE_CODE(TYPE_OF) {
                    {
                        Value v = *(--stackTop);
                        *stackTop++ = Value(v.typeName());
                    }
                    DISPATCH();
                }
                CASE_CODE(IS_INSTANCE_OF) {
                    {
                        std::string className = (*(--stackTop)).toString();
                        Value v = *(--stackTop);
                        bool result = false;
                        
                        if (className == "Number") {
                            result = v.isInteger() || v.isFloat();
                        } else if (className == "Boolean") {
                            result = v.isBool();
                        } else if (className == "Integer") {
                            result = v.isInteger();
                        } else if (className == "Float") {
                            result = v.isFloat();
                        } else if (className == "String") {
                            result = v.isString();
                        } else if (className == "Array") {
                            result = v.isArray();
                        } else if (className == "Dictionary") {
                            result = v.isDictionary();
                        } else if (className == "Function") {
                            result = v.isFunction() || v.isNativeFunction() || v.isBoundMethod() || v.isClosure();
                        } else if (className == "Nil") {
                            result = v.isNil();
                        } else if (v.isInstance()) {
                            auto inst = v.asInstance();
                            auto currentClass = inst->klass;
                            while (currentClass) {
                                if (currentClass->name == className || currentClass->implementsInterface(className)) {
                                    result = true;
                                    break;
                                }
                                currentClass = currentClass->parent;
                            }
                        } else if (v.isClass()) {
                            auto currentClass = v.asClass();
                            while (currentClass) {
                                if (currentClass->name == className || currentClass->implementsInterface(className)) {
                                    result = true;
                                    break;
                                }
                                currentClass = currentClass->parent;
                            }
                        }
                        *stackTop++ = Value(result);
                    }
                    DISPATCH();
                }

                CASE_CODE(OP_AWAIT) {
                    {
                        Value futVal = *(stackTop - 1);
                        if (futVal.isFuture()) {
                            auto fut = futVal.asFuture();
                            if (fut->isReady()) {
                                if (fut->isError()) {
                                    SYNC_IP();
                                    throwException("Exception", fut->getError());
                                    RAISE_FAULT();
                                } else {
                                    *(stackTop - 1) = fut->get();
                                }
                            } else {
                                if (cxxFrameDepth > 0) {
                                    SYNC_IP();
                                    throwException("RuntimeError", "Cannot await inside a native callback (e.g. map, filter)");
                                    RAISE_FAULT();
                                }
                                SYNC_IP();
                                 if (this->isWorkerThread) {
                                    {
                                        GCSafeRegion safe;
                                        fut->wait();
                                    }
                                    if (fut->isError()) {
                                        throwException("Exception", fut->getError());
                                        RAISE_FAULT();
                                    } else {
                                        *(stackTop - 1) = fut->get();
                                    }
                                } else {
                                    this->isYielded = true;
                                    this->stackTop = stackTop;
                                    globalEnv->enableGlobalSlotSynchronization();
                                
                                std::shared_ptr<BytecodeVM> sharedVM = this->shared_from_this();

                                fut->then([sharedVM, fut]() {
                                    EventLoop::instance().pushTask([sharedVM, fut]() {
                                        sharedVM->isYielded = false;
                                        if (fut->isError()) {
                                            if (!sharedVM->frames.empty()) {
                                                sharedVM->frames.back().ip -= 1;
                                            }
                                        } else {
                                            *(sharedVM->stackTop - 1) = fut->get();
                                        }
                                        sharedVM->run(0);
                                        
                                        if (!sharedVM->isYielded && sharedVM->taskFuture) {
                                            if (sharedVM->isExceptionPending || !sharedVM->pendingException.isNil()) {
                                                std::string errMsg = !sharedVM->pendingException.isNil() ? sharedVM->pendingException.toString() : "Async task failed with an exception";
                                                sharedVM->taskFuture->setError(errMsg);
                                            } else {
                                                Value result = (sharedVM->stackTop > sharedVM->stack.data()) ? *(sharedVM->stackTop - 1) : Value();
                                                sharedVM->taskFuture->set(result);
                                            }
                                        }
                                    });
                                });
                                return;
                            }}
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(MAKE_INTERFACE) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        uint8_t methodCount = READ_BYTE();
                        const std::string& name = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        
                        std::vector<std::string> methods;
                        for (int i = 0; i < methodCount; i++) {
                            methods.push_back((*(--stackTop)).toString());
                        }
                        std::reverse(methods.begin(), methods.end());
                        
                        auto iface = std::make_shared<EZInterface>(name, methods);
                        *stackTop++ = Value(iface);
                    }
                    DISPATCH();
                }

                CASE_CODE(MAKE_CLASS) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        uint8_t memberCount = READ_BYTE();
                        uint8_t interfaceCount = READ_BYTE();
                        uint8_t validatorCount = READ_BYTE();  // NEW
                        const std::string& className = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        auto klass = std::make_shared<EZClass>(className);
                        CycleCollector::instance().track(klass, ValueType::CLASS);
                        
                        // 1. Pop behavior metadata (pushed last, so pop first)
                        // Pop validators: each is [field, rule, param, message]
                        for (int i = 0; i < validatorCount; i++) {
                            FieldValidator fv;
                            fv.message = (*(--stackTop)).toString();
                            fv.param   = *(--stackTop);
                            fv.rule    = (*(--stackTop)).toString();
                            fv.field   = (*(--stackTop)).toString();
                            klass->validators.push_back(std::move(fv));
                        }
                        if (validatorCount > 0) klass->behaviors.validated = true;
                        
                        // Pop snapshot flag
                        klass->behaviors.snapshot = (*(--stackTop)).asBool();
                        
                        // Pop audited flag
                        klass->behaviors.audited = (*(--stackTop)).asBool();

                        // 2. Pop Interfaces
                        std::vector<std::shared_ptr<EZInterface>> interfaces;
                        for (int i = 0; i < interfaceCount; i++) {
                            Value v = *(--stackTop);
                            if (v.type() == ValueType::INTERFACE) {
                                auto iface = std::get<std::shared_ptr<EZInterface>>(v.m_data);
                                interfaces.push_back(iface);
                                klass->interfaces.push_back(iface->name);
                            }
                        }

                        // 3. Pop Members
                        for (int i = 0; i < memberCount; i++) {
                            Value isPublicVal = *(--stackTop);
                            Value isStaticVal = *(--stackTop);
                            Value val = *(--stackTop);
                            Value key = *(--stackTop);
                            bool isPublic = isPublicVal.asBool();
                            bool isStatic = isStaticVal.asBool();
                            std::string memberName = key.toString();
                            
                            // Track visibility
                            klass->visibility[memberName] = isPublic;
                            
                            if (val.isClosure()) {
                                // Bind the method to this class for runtime access control
                                val.asClosure()->function->className = className;
                                if (val.asClosure()->function->hasCached) {
                                    klass->behaviors.hasCached = true;
                                }
                            }
                            
                            if (isStatic) {
                                klass->staticMembers[memberName] = val;
                            } else {
                                klass->methods[memberName] = val;
                            }
                        }

                        // 4. Pop Parent class (pushed first, so pop last)
                        Value parentVal = *(--stackTop);

                        if (parentVal.isClass()) {
                            klass->parent = parentVal.asClass();
                            if (klass->parent->behaviors.hasCached) {
                                klass->behaviors.hasCached = true;
                            }
                            // Inherit methods from parent
                            for (auto& [name, method] : klass->parent->methods) {
                                if (klass->methods.find(name) == klass->methods.end()) {
                                    klass->methods[name] = method;
                                }
                            }
                            // Inherit visibility from parent
                            for (auto& [name, isPublic] : klass->parent->visibility) {
                                if (klass->visibility.find(name) == klass->visibility.end()) {
                                    klass->visibility[name] = isPublic;
                                }
                            }
                        }

                        // Members and any inherited methods are in place now, so
                        // this is the point at which the attribute-hook flags can
                        // be settled. Doing it once here is what keeps the
                        // per-write cost on the property store path to one bool.
                        klass->refreshAttrHookFlags();

                        // Validate interfaces
                        for (const auto& iface : interfaces) {
                            for (const auto& methodName : iface->requiredMethods) {
                                if (klass->methods.find(methodName) == klass->methods.end()) {
                                    SYNC_IP();
                                    runtimeError("Model '" + className + "' fails to implement interface '" + 
                                                 iface->name + "': missing task '" + methodName + "'");
                                    RAISE_FAULT();
                                }
                            }
                        }

                        globalEnv->define(className, Value(klass));
                        *stackTop++ = Value(klass);
                    }
                    DISPATCH();
                }
                CASE_CODE(LINE)      frame->line = READ_SHORT(); DISPATCH();
                CASE_CODE(BREAKPOINT) SYNC_IP(); /* debug hook */ DISPATCH();

                CASE_CODE(GET_METHOD) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        const std::string& method = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                        Value instVal = *(stackTop - 1);
                        if (instVal.isInstance()) {
                            auto inst = instVal.asInstance();
                            CHECK_VISIBILITY(inst->klass, method);
                            Value m = inst->klass->methods.count(method) ? inst->klass->methods.at(method) : Value();
                            --stackTop;
                            if (m.isNil()) *stackTop++ = Value();
                            else if (m.isFunction() || m.isClosure() || m.isNativeFunction()) *stackTop++ = Value(std::make_shared<EZBoundMethod>(instVal, m));
                            else *stackTop++ = m;
                        } else {
                            SYNC_IP();
                            runtimeError("Cannot get method from non-instance");
                            this->stackTop = stackTop;
                            return;
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(CLOSURE) {
                    {
                        uint16_t nestedIdx = READ_SHORT();
                        BytecodeFunctionPtr func = frame->function->nestedFunctions[nestedIdx];
                        auto closure = std::make_shared<EZClosure>(func);
                        for (int i = 0; i < (int)func->upvalues.size(); i++) {
                            uint8_t isLocal = READ_BYTE();
                            // 16-bit: the index addresses a slot in the
                            // enclosing frame, which can now exceed 255.
                            uint16_t index = READ_SHORT();
                            if (isLocal) {
                                closure->upvalues.push_back(captureUpvalue(frame->slots + index));
                            } else {
                                // index is into the enclosing closure's upvalue list
                                closure->upvalues.push_back(frameUpvalues.back().upvalues[index]);
                            }
                        }
                        // makeClosure(), not Value(closure): the raw constructor
                        // skips CycleCollector::track(), so closures built here
                        // -- which is every closure in ordinary EZ code -- were
                        // never candidates. A container holding a closure that
                        // captures it back therefore had an edge pointing
                        // outside the candidate set and could never be
                        // collected.
                        *stackTop++ = Value::makeClosure(closure);
                    }
                    DISPATCH();
                }

                CASE_CODE(TRY_START) {
                    uint32_t offset = READ_INT();
                    TryBlock tb;
                    tb.frameIdx = frames.size() - 1;
                    tb.catchIp = ip + offset;
                    tb.stackTop = stackTop;
                    tryStack.push_back(tb);
                    DISPATCH();
                }

                CASE_CODE(TRY_END) {
                    if (!tryStack.empty()) tryStack.pop_back();
                    DISPATCH();
                }

                CASE_CODE(FINALLY_START) {
                    // Mark that we are inside a finally block. No-op for execution flow.
                    DISPATCH();
                }

                CASE_CODE(FINALLY_END) {
                    // If there is a pending exception saved before entering finally, re-throw it now.
                    if (!pendingException.isNil()) {
                        Value exc = pendingException;
                        pendingException = Value(); // Clear it

                        if (ownsTryBlock()) {
                            TryBlock tb = tryStack.back(); tryStack.pop_back();
                            while (frames.size() > tb.frameIdx + 1) {
                                closeUpvalues(frames.back().slots);
                                frames.pop_back(); frameUpvalues.pop_back();
                            }
                            this->stackTop = tb.stackTop;
                            LOAD_FRAME();
                            ip = tb.catchIp;
                            *stackTop++ = exc;
                        } else if (!tryStack.empty()) {
                            // Handler belongs to a caller's frame; hand it back
                            // via pendingException and return, rather than
                            // unwinding a C++ exception out of this dispatch (see
                            // OP_THROW for why that is unsafe).
                            pendingException = exc;
                            SYNC_IP();
                            return;
                        } else {
                            SYNC_IP();
                            runtimeError("Uncaught exception: " + exceptionMessage(exc));
                            return;
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(THROW) {
                    {
                        Value exc = *(--stackTop);
                        
                        if (exc.isDictionary()) {
                            auto dict = exc.asDictionaryPtr();
                            if (dict->has("stackTrace")) {
                                std::string st = "";
                                for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
                                    int currentLine = it->line;
                                    if (it->function && !it->function->chunk.lines.empty()) {
                                        size_t offset = (size_t)(it->ip - it->function->chunk.code.data());
                                        if (offset > 0) offset--;
                                        if (offset < it->function->chunk.lines.size()) {
                                            currentLine = (int)it->function->chunk.lines[offset];
                                        }
                                    }
                                    std::string fn = it->functionName().empty() ? "<script>" : it->functionName();
                                    st += "  File \"" + (it->filename().empty() ? "<unknown>" : it->filename()) +
                                          "\", line " + std::to_string(currentLine) +
                                          ", in " + fn + "\n";
                                }
                                dict->modifyMap([&](auto& m) { m["stackTrace"] = Value(st); });
                            }
                        }
                        
                        pendingException = exc;
                        if (ownsTryBlock()) {
                            TryBlock tb = tryStack.back(); tryStack.pop_back();
                            while (frames.size() > tb.frameIdx + 1) {
                                closeUpvalues(frames.back().slots);
                                frames.pop_back(); frameUpvalues.pop_back();
                            }
                            this->stackTop = tb.stackTop;
                            LOAD_FRAME();
                            ip = tb.catchIp;
                            *stackTop++ = exc;
                            // The handler now owns the exception (it is on the
                            // stack as the caught variable), so it is no longer
                            // "propagating". Clear it: execute()/callFunction now
                            // read a leftover pendingException as an unhandled
                            // error, and a stale one from a CAUGHT throw made
                            // every try/catch script exit 70.
                            pendingException = Value();
                        } else if (!tryStack.empty()) {
                            // A handler exists, but it lives in a frame belonging
                            // to an OUTER run() -- we are inside a re-entrant call
                            // (a constructor, an FFI callback, a sort comparator).
                            //
                            // Do NOT jump to it (that resumes the caller's
                            // bytecode inside THIS run, and callFunction then
                            // rewinds the stack underneath it), and do NOT throw a
                            // C++ exception out of here: unwinding out of run()'s
                            // computed-goto dispatch corrupts the C++ unwinder and
                            // crashed hard under the event loop (an FFI callback
                            // whose body hit a runtime error took the process
                            // down). Hand the exception back via pendingException
                            // and RETURN; callFunction() re-raises it from
                            // normal-function context so it reaches the dispatch
                            // that owns the handler.
                            pendingException = exc;
                            SYNC_IP();
                            return;
                        } else {
                            SYNC_IP();
                            runtimeError("Uncaught exception: " + exceptionMessage(exc));
                            return;
                        }
                    }
                    DISPATCH();
                }

                // Reached (via a plain goto from DISPATCH) when a doXXX helper
                // faulted: runtimeError set pendingException + running=false and
                // the helper caught the C++ throw in its OWN simple frame, so no
                // exception unwound through this computed-goto dispatch. Route it
                // to the owning try exactly like OP_THROW -- but with a goto, not
                // a C++ throw, because a throw from here loses run()'s landing pad
                // and crashes (fatally under the libuv event loop that drives
                // every ffi callback / ezweb handler).
                handle_vm_fault: {
                    if (pendingException.isNil()) { running = true; DISPATCH(); } // defensive
                    if (ownsTryBlock()) {
                        running = true;   // resume execution in the catch handler
                        TryBlock tb = tryStack.back(); tryStack.pop_back();
                        while (frames.size() > tb.frameIdx + 1) {
                            closeUpvalues(frames.back().slots);
                            frames.pop_back(); frameUpvalues.pop_back();
                        }
                        this->stackTop = tb.stackTop;
                        LOAD_FRAME();
                        ip = tb.catchIp;
                        *stackTop++ = pendingException;
                        pendingException = Value();
                        DISPATCH();
                    } else if (!tryStack.empty()) {
                        // The owning handler is in a caller's frame. Leave the
                        // fault in place (pendingException set, running=false) and
                        // return; callFunction() re-raises it from ordinary code.
                        SYNC_IP();
                        return;
                    } else {
                        // Uncaught: runtimeError already printed. Return with the
                        // fault recorded so the caller/driver can see it.
                        SYNC_IP();
                        return;
                    }
                }

                CASE_CODE(ADD_LOCAL_LOCAL) {
                    uint8_t dstSlot = READ_BYTE();
                    uint8_t srcSlot = READ_BYTE();
                    Value& dst = frame->slots[dstSlot];
                    const Value& src = frame->slots[srcSlot];
                    if (__builtin_expect(dst.isInteger() && src.isInteger(), 1)) {
                        dst = Value(wrapAdd(dst.asInteger(), src.asInteger()));
                    } else if (dst.isFloat() && src.isFloat()) {
                        dst = Value(dst.asFloat() + src.asFloat());
                    } else if (dst.isInteger() && src.isFloat()) {
                        dst = Value((double)dst.asInteger() + src.asFloat());
                    } else if (dst.isFloat() && src.isInteger()) {
                        dst = Value(dst.asFloat() + (double)src.asInteger());
                    } else if (dst.isString() && src.isString()) {
                        dst = Value(dst.asString() + src.asString());
                    } else if (dst.isInstance()) {
                        // The compiler fuses the extremely common `x = x + y`
                        // accumulator pattern into this single opcode whenever
                        // both operands are locals -- but unlike the plain ADD
                        // opcode below, this fast path was never taught about
                        // operator-overload models (`task +(other) { ... }`), so
                        // `total = total + item` silently broke (fell through
                        // to the generic "'+' operands must be numbers, strings,
                        // or arrays" error) for exactly the accumulator style of
                        // code operator overloading exists to support, even
                        // though `out (total + item)` -- same operator, same
                        // operands, just not auto-fused into this opcode --
                        // worked fine. See callFunction() note on PRINT_STR:
                        // this must run the call to completion synchronously
                        // (dst has to hold the real result before DISPATCH()
                        // moves on), not splice dispatchCall() in and assume
                        // it already ran.
                        Value method = dst.asInstance()->getProperty("+");
                        if (method.isCallable()) {
                            SYNC_IP();
                            this->stackTop = stackTop;
                            Value bound = Value(std::make_shared<EZBoundMethod>(dst, method));
                            Value result = callFunction(bound, {src});
                            LOAD_FRAME();
                            stackTop = this->stackTop;
                            frame->slots[dstSlot] = result;
                        } else {
                            *stackTop++ = dst;
                            *stackTop++ = src;
                            SYNC_IP();
                            doAdd();
                            if (__builtin_expect(!running, 0)) { RAISE_FAULT(); }
                            LOAD_FRAME();
                            frame->slots[dstSlot] = *(--stackTop);
                        }
                    } else {
                        *stackTop++ = dst;
                        *stackTop++ = src;
                        SYNC_IP();
                        doAdd();
                        if (__builtin_expect(!running, 0)) { RAISE_FAULT(); }
                        LOAD_FRAME();
                        dst = *(--stackTop);
                    }
                    DISPATCH();
                }

                CASE_CODE(SUB_LOCAL_LOCAL) {
                    uint8_t dstSlot = READ_BYTE();
                    uint8_t srcSlot = READ_BYTE();
                    Value& dst = frame->slots[dstSlot];
                    const Value& src = frame->slots[srcSlot];
                    if (__builtin_expect(dst.isInteger() && src.isInteger(), 1)) {
                        dst = Value(wrapSub(dst.asInteger(), src.asInteger()));
                    } else if (dst.isFloat() && src.isFloat()) {
                        dst = Value(dst.asFloat() - src.asFloat());
                    } else if (dst.isInteger() && src.isFloat()) {
                        dst = Value((double)dst.asInteger() - src.asFloat());
                    } else if (dst.isFloat() && src.isInteger()) {
                        dst = Value(dst.asFloat() - (double)src.asInteger());
                    } else if (dst.isInstance()) {
                        // See the matching note on ADD_LOCAL_LOCAL: this fast
                        // path for `x = x - y` was never taught about `task
                        // -(other)` overloads either.
                        Value method = dst.asInstance()->getProperty("-");
                        if (method.isCallable()) {
                            SYNC_IP();
                            this->stackTop = stackTop;
                            Value bound = Value(std::make_shared<EZBoundMethod>(dst, method));
                            Value result = callFunction(bound, {src});
                            LOAD_FRAME();
                            stackTop = this->stackTop;
                            frame->slots[dstSlot] = result;
                        } else {
                            *stackTop++ = dst;
                            *stackTop++ = src;
                            SYNC_IP();
                            doSubtract();
                            if (__builtin_expect(!running, 0)) { RAISE_FAULT(); }
                            LOAD_FRAME();
                            frame->slots[dstSlot] = *(--stackTop);
                        }
                    } else {
                        *stackTop++ = dst;
                        *stackTop++ = src;
                        SYNC_IP();
                        doSubtract();
                        if (__builtin_expect(!running, 0)) { RAISE_FAULT(); }
                        LOAD_FRAME();
                        dst = *(--stackTop);
                    }
                    DISPATCH();
                }

                CASE_CODE(INC_LOCAL_BY) {
                    uint8_t dstSlot = READ_BYTE();
                    int8_t imm = static_cast<int8_t>(READ_BYTE());
                    Value& dst = frame->slots[dstSlot];
                    if (__builtin_expect(dst.isInteger(), 1)) {
                        dst = Value(wrapAdd(dst.asInteger(), (long long)imm));
                    } else if (dst.isFloat()) {
                        dst = Value(dst.asFloat() + imm);
                    } else {
                        *stackTop++ = dst;
                        *stackTop++ = Value((long long)imm);
                        SYNC_IP();
                        doAdd();
                        if (__builtin_expect(!running, 0)) { RAISE_FAULT(); }
                        LOAD_FRAME();
                        dst = *(--stackTop);
                    }
                    DISPATCH();
                }

                CASE_CODE(ADD_GLOBAL_LOCAL) {
                    uint16_t globalSlot = READ_SHORT();
                    uint8_t localSlot = READ_BYTE();
                    const Value src = frame->slots[localSlot];
                    Value dst;
                    bool validSlot = false;
                    bool primitiveHandled = false;
                    auto updateSlot = [&]() {
                        if (__builtin_expect(globalSlot < globalEnv->globalSlots.size(), 1)) {
                            validSlot = true;
                            Value& slotValue = globalEnv->globalSlots[globalSlot];
                            // Keep primitive read-modify-write operations atomic
                            // across VMs. The fallback below can invoke EZ code,
                            // so it must run after releasing the slot lock.
                            if (__builtin_expect(slotValue.isInteger() && src.isInteger(), 1)) {
                                slotValue = Value(wrapAdd(slotValue.asInteger(), src.asInteger()));
                                primitiveHandled = true;
                            } else if (slotValue.isFloat() && src.isFloat()) {
                                slotValue = Value(slotValue.asFloat() + src.asFloat());
                                primitiveHandled = true;
                            } else if (slotValue.isInteger() && src.isFloat()) {
                                slotValue = Value((double)slotValue.asInteger() + src.asFloat());
                                primitiveHandled = true;
                            } else if (slotValue.isFloat() && src.isInteger()) {
                                slotValue = Value(slotValue.asFloat() + (double)src.asInteger());
                                primitiveHandled = true;
                            } else if (slotValue.isString() && src.isString()) {
                                slotValue = Value(slotValue.asString() + src.asString());
                                primitiveHandled = true;
                            } else {
                                dst = slotValue;
                            }
                        }
                    };
                    if (globalEnv->globalSlotsNeedSynchronization.load(std::memory_order_acquire)) {
                        std::unique_lock<std::shared_mutex> lock(globalEnv->slotMutex);
                        updateSlot();
                    } else {
                        updateSlot();
                    }
                    auto storeGlobalSlot = [&](const Value& value) {
                        if (globalEnv->globalSlotsNeedSynchronization.load(std::memory_order_acquire)) {
                            std::unique_lock<std::shared_mutex> lock(globalEnv->slotMutex);
                            if (globalSlot < globalEnv->globalSlots.size())
                                globalEnv->globalSlots[globalSlot] = value;
                        } else if (globalSlot < globalEnv->globalSlots.size()) {
                            globalEnv->globalSlots[globalSlot] = value;
                        }
                    };
                    if (validSlot && !primitiveHandled) {
                        if (dst.isInstance()) {
                            // Same gap as ADD_LOCAL_LOCAL, for the equally common
                            // case where the accumulator is a script-level (i.e.
                            // global-slot) variable rather than a function-local
                            // one -- `total = total + item` at top level, exactly
                            // as in the docs' own Vector example, silently broke
                            // for models with `task +(other)` overloads. Re-fetch
                            // the slot by index after the call rather than reusing
                            // `dst`: callFunction() can grow globalSlots (e.g. the
                            // callee defines something new at global scope),
                            // reallocating the vector and invalidating the
                            // reference taken before the call.
                            Value method = dst.asInstance()->getProperty("+");
                            if (method.isCallable()) {
                                SYNC_IP();
                                this->stackTop = stackTop;
                                Value bound = Value(std::make_shared<EZBoundMethod>(dst, method));
                                Value result = callFunction(bound, {src});
                                LOAD_FRAME();
                                stackTop = this->stackTop;
                                storeGlobalSlot(result);
                            } else {
                                *stackTop++ = dst;
                                *stackTop++ = src;
                                SYNC_IP();
                                doAdd();
                                if (__builtin_expect(!running, 0)) { RAISE_FAULT(); }
                                LOAD_FRAME();
                                Value result = *(--stackTop);
                                storeGlobalSlot(result);
                            }
                        } else {
                            *stackTop++ = dst;
                            *stackTop++ = src;
                            SYNC_IP();
                            doAdd();
                            if (__builtin_expect(!running, 0)) { RAISE_FAULT(); }
                            LOAD_FRAME();
                            Value result = *(--stackTop);
                            storeGlobalSlot(result);
                        }
                    }
                    goto dispatch_start;
                }

                CASE_CODE(PRINT_STR) {
                    Value v = *(stackTop - 1);
                    if (__builtin_expect(v.isString(), 1)) {
                        --stackTop;
                        std::cout << v.asString() << "\n";
                    } else if (v.isInteger()) {
                        --stackTop;
                        std::cout << v.asInteger() << "\n";
                    } else if (v.isFloat()) {
                        --stackTop;
                        std::cout << formatDouble(v.asFloat()) << "\n";
                    } else if (v.isBool()) {
                        --stackTop;
                        std::cout << (v.asBool() ? "true\n" : "false\n");
                    } else if (v.isNil()) {
                        --stackTop;
                        std::cout << "nil\n";
                    } else if (v.isInstance()) {
                        // PRINT_STR is the fused "toString + print" fast path the
                        // compiler actually emits for `out expr` (see PRINT below,
                        // which has this same check but is effectively unreachable
                        // dead code since the compiler never emits plain PRINT) --
                        // without this, `out obj` silently skipped any user-defined
                        // toString() and printed the bare "<instance>" placeholder.
                        //
                        // This must go through callFunction(), NOT a hand-rolled
                        // dispatchCall()+LOAD_FRAME() splice: dispatchCall() on a
                        // bytecode function doesn't run it to completion, it just
                        // switches `frame` to the callee and returns, expecting the
                        // *outer* interpreter loop to execute the callee's bytecode
                        // and eventually come back via its own RETURN. Reading the
                        // "result" immediately afterward (as PRINT and TO_STRING
                        // both do) reads whatever garbage is on the stack at that
                        // instant, then DISPATCH()es into the callee's bytecode
                        // completely disconnected from this print -- which is how
                        // `self` ended up bound to a stray string. callFunction()
                        // (already used the same way for constructor calls) runs a
                        // real nested loop to completion and hands back the actual
                        // result synchronously, which is what a call spliced into
                        // the middle of another opcode's handling actually needs.
                        --stackTop;
                        auto inst = v.asInstance();
                        Value method = inst->getProperty("toString");
                        if (method.isCallable()) {
                            SYNC_IP();
                            this->stackTop = stackTop;
                            Value result = inst->hasProperty("toString")
                                ? callFunction(method, {})
                                : callFunction(method, {v});
                            LOAD_FRAME();
                            stackTop = this->stackTop;
                            std::cout << result.toString() << "\n";
                        } else {
                            std::cout << v.toString() << "\n";
                        }
                    } else {
                        --stackTop;
                        std::cout << v.toString() << "\n";
                    }
                    goto dispatch_start;
                }

                CASE_CODE(INVOKE_METHOD) {
                    {
                        uint16_t nameIdx = READ_SHORT();
                        uint16_t icIdx = READ_SHORT();
                        uint8_t argCount = READ_BYTE();
                        Value* start = stackTop - (argCount + 1);
                        // Borrow the receiver for lookup. The stack owns it until
                        // the arguments are shifted or the callee replaces it.
                        const Value& receiver = *start;
                        
                        if (__builtin_expect(receiver.isInstance(), 1)) {
                            const auto& inst = std::get<Value::InstancePtr>(receiver.m_data);
                            ICCacheEntry* ic = inlineCache(icIdx);
                            
                            Value methodVal;
                            bool isGenuineMethod = false;
                            if (__builtin_expect(ic && ic->klass == inst->klass.get() && ic->shape == inst->shape, 1)) {
                                methodVal = ic->methodValue;
                                isGenuineMethod = true;
                            } else {
                                const std::string& propName = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                                CHECK_VISIBILITY(inst->klass, propName);
                                bool isField = inst->hasProperty(propName);
                                Value val = inst->getProperty(propName);
                                if (!isField && (val.isFunction() || val.isClosure() || val.isNativeFunction())) {
                                    if (ic) {
                                        ic->shape = inst->shape;
                                        ic->klass = inst->klass.get();
                                        ic->methodValue = val;
                                    }
                                    methodVal = std::move(val);
                                    isGenuineMethod = true;
                                } else if (!val.isNil()) {
                                    methodVal = std::move(val);
                                } else {
                                    Value hook = findGetattrHook(receiver, propName);
                                    if (hook.isCallable()) {
                                        methodVal = Value(std::make_shared<EZBoundMethod>(receiver, hook));
                                    } else {
                                        SYNC_IP();
                                        throwException("AttributeError",
                                            "'" + inst->klass->name + "' has no property or method '" + propName + "'" +
                                            ezDidYouMean(propName, ezInstanceNames(inst)));
                                        RAISE_FAULT();
                                    }
                                }
                            }
                            
                            SYNC_IP();
                            if (isGenuineMethod) {
                                // dispatchCall counts self in its one-byte argument count.
                                // Reject overflow before moving any stack slots.
                                if (argCount == 255) {
                                    this->stackTop = stackTop;
                                    runtimeError("Too many arguments to method call (max 254)");
                                    RAISE_FAULT();
                                }
                                for (int i = (int)argCount; i >= 0; --i) {
                                    start[i + 1] = std::move(start[i]);
                                }
                                stackTop++;
                                ++argCount;
                            }
                            // Keep the selected callable in its stack slot across
                            // dispatch, even when a callback changes the cache.
                            *start = std::move(methodVal);
                            this->stackTop = stackTop;
                            if (dispatchCall(*start, argCount, false, ip)) {
                                LOAD_FRAME();
                            } else {
                                REFRESH_FRAME();
                            }
                            stackTop = this->stackTop;
                        } else if (receiver.isClass()) {
                            auto klass = receiver.asClass();
                            const std::string& propName = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                            CHECK_VISIBILITY(klass, propName);
                            // Same special case the generic GET_PROPERTY handler
                            Value member = klass->getStaticMember(propName);
                            if (!member.isCallable()) {
                                SYNC_IP();
                                throwException("AttributeError", "Class '" + klass->name + "' has no static method '" + propName + "'");
                                RAISE_FAULT();
                            }
                            *start = member;
                            SYNC_IP();
                            this->stackTop = stackTop;
                            if (dispatchCall(member, argCount, false, ip)) {
                                LOAD_FRAME();
                            } else {
                                REFRESH_FRAME();
                            }
                            stackTop = this->stackTop;
                        } else if (receiver.isDictionary()) {
                            auto dictPtr = receiver.asDictionaryPtr();
                            const std::string& propName = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                            Value val = dictPtr->get(propName);
                            if (!val.isCallable()) {
                                SYNC_IP();
                                runtimeError("'" + propName + "' is not callable on dictionary");
                                RAISE_FAULT();
                            }
                            *start = val;
                            SYNC_IP();
                            this->stackTop = stackTop;
                            if (dispatchCall(val, argCount, false, ip)) {
                                LOAD_FRAME();
                            } else {
                                REFRESH_FRAME();
                            }
                            stackTop = this->stackTop;
                        } else if (receiver.isIterator()) {
                            receiver.asIterator()->markShared();
                            const std::string& propName = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                            if (propName == "iter" && argCount == 0) {
                                // The receiver is already the result.
                                stackTop = start + 1;
                            } else if (propName == "next" && argCount == 0) {
                                Value nextValue;
                                const auto status = receiver.asIterator()->next(nextValue);
                                if (status == EZIterator::NextStatus::MODIFIED) {
                                    SYNC_IP();
                                    throwException("RuntimeError", "dictionary changed during iteration");
                                    RAISE_FAULT();
                                }
                                *start = status == EZIterator::NextStatus::END
                                    ? Value::makeStopIteration() : std::move(nextValue);
                                stackTop = start + 1;
                            } else {
                                SYNC_IP();
                                throwException("AttributeError", "iterator has no method '" + propName + "'");
                                RAISE_FAULT();
                            }
                        } else {
                            const std::string& propName = std::get<std::string>(frame->function->chunk.getConstant(nameIdx).value);
                            SYNC_IP();
                            // EZ has no dot-methods on primitives (arrays, strings, numbers, ...) --
                            // operations like this are global functions instead, e.g. pop(arr) rather
                            // than arr.pop(). If a global with this exact name exists, say so directly
                            // instead of leaving the person to guess whether 'pop' exists at all.
                            if (globalEnv->contains(propName)) {
                                runtimeError("'" + receiver.typeName() + "' has no method '" + propName +
                                             "' -- EZ doesn't have methods on " + receiver.typeName() +
                                             "s. Did you mean the function " + propName + "(...) instead, e.g. " +
                                             propName + "(x" + (argCount > 0 ? ", ...)" : ")") + "?");
                            } else {
                                runtimeError("Cannot call method '" + propName + "' on " + receiver.typeName() +
                                             " -- EZ doesn't have methods on " + receiver.typeName() + "s, only global functions");
                            }
                            RAISE_FAULT();
                        }
                    }
                    DISPATCH();
                }

                CASE_CODE(END) {
                    running = false;
                    goto end_run;
                }

            end_run:
                SYNC_IP();
                this->stackTop = stackTop;
            } // closes switch body
#if !defined(__GNUC__) || defined(__clang__)
            } // closes while loop body from INTERPRET_LOOP
#endif

    } catch (const RuntimeError& e) {
        if (ownsTryBlock()) {
            TryBlock tb = tryStack.back(); tryStack.pop_back();
            while (frames.size() > tb.frameIdx + 1) {
                closeUpvalues(frames.back().slots);
                frames.pop_back(); frameUpvalues.pop_back();
            }
            this->stackTop = tb.stackTop;
            LOAD_FRAME();
            ip = tb.catchIp;
            *stackTop++ = e.value.isNil() ? Value(e.what()) : e.value;
            pendingException = Value(); // Clear pending exception after catch
            running = true;
            // Invariant: LOAD_FRAME() refreshes local stackTop and ip pointers from the restored CallFrame.
            // this->stackTop is restored to the exact level it was at the start of the 'try' block.
            goto dispatch_start;
        }
        if (!tryStack.empty()) {
            // The handler belongs to a caller's frame -- see ownsTryBlock().
            // Do NOT rethrow the C++ exception out of this dispatch (it corrupts
            // the unwinder under the event loop). Record it and return; the
            // caller (callFunction) re-raises it toward the owning dispatch.
            pendingException = e.value.isNil() ? Value(e.what()) : e.value;
            SYNC_IP();
            return;
        }
        // Uncaught RuntimeError: already printed in runtimeError() (if not async task)
        pendingException = e.value.isNil() ? Value(e.what()) : e.value;
        SYNC_IP();
    } catch (const std::exception& e) {
        if (!tryStack.empty() && !ownsTryBlock()) {
            // Handler belongs to a caller; hand back via pendingException.
            pendingException = Value(e.what());
            SYNC_IP();
            return;
        }
        if (!tryStack.empty()) {
            TryBlock tb = tryStack.back(); tryStack.pop_back();
            while (frames.size() > tb.frameIdx + 1) {
                closeUpvalues(frames.back().slots);
                frames.pop_back(); frameUpvalues.pop_back();
            }
            this->stackTop = tb.stackTop;
            LOAD_FRAME();
            ip = tb.catchIp;
            *stackTop++ = Value(e.what());
            pendingException = Value(); // Clear pending exception after catch
            running = true;
            goto dispatch_start;
        }
        // Uncaught std exception Ã¢â‚¬â€  format like our runtime errors
        pendingException = Value(e.what());
        if (!isAsyncTask) {
            std::string fname = frames.empty() ? "" : frames.back().filename();
            int ln = frames.empty() ? 0 : frames.back().line;
            std::cerr << "\nError: " << e.what() << std::endl;
            if (ln > 0) std::cerr << "  at line " << ln;
            if (!fname.empty()) std::cerr << " in " << fname;
            if (ln > 0 || !fname.empty()) std::cerr << std::endl;
            printStackTrace();
        }
        running = false;
        SYNC_IP();
    }
}

#undef READ_CONST

// ============================================================================
// Call Dispatch Helper
// ============================================================================

bool BytecodeVM::dispatchCall(const Value& callee, uint8_t argCount, bool bypassAsyncCheck,
                              const uint8_t* callSiteIp) {
    if (callee.isNativeFunction()) {
        auto native = callee.asNativeFunction();
        int arity = native->arity;

        // Arity gate: fixed-arity natives (arity >= 0) must receive AT LEAST
        // that many arguments. Variadic natives (arity == -1) skip the check.
        // We check `<` instead of `!=` because native methods (BoundMethods)
        // have `self` injected into `argCount` by the VM, making `argCount`
        // larger than the user-facing `arity`.
        // This still prevents the UB crash where a call site provides too few
        // arguments, causing `args[N]` to read out of bounds.
        // `self` counts in argCount for a method but not in `arity` (see
        // NativeFunction::isMethod), so a method needs arity + 1.
        const int selfSlots = native->isMethod ? 1 : 0;
        if (arity >= 0 && static_cast<int>(argCount) < arity + selfSlots) {
            runtimeError(native->name + "() expected " + std::to_string(arity) +
                         " argument(s), got " +
                         std::to_string(static_cast<int>(argCount) - selfSlots));
            return false;
        }

        // A builtin such as map can re-enter this VM. Take the spare buffer
        // out of the VM for the duration of the call so nested calls cannot
        // overwrite our arguments or invalidate references to them.
        size_t oldTopOffset = static_cast<size_t>(stackTop - stack.data());
        std::vector<Value> args;
        args.swap(spareBuiltinArgs);

        try {
            args.assign(stackTop - argCount, stackTop);
            Value result = native->function(*this, args);
            // If the native function set an EZ exception but returned normally 
            // (e.g. via interp.runtimeError() -> return Value()), we MUST abort the dispatch!
            if (isExceptionPending || !pendingException.isNil()) {
                return false;
            }
            
            // NOW we pop everything and push the result
            stackTop = stack.data() + oldTopOffset - (argCount + 1);
            Value* oldTopPtr = stack.data() + oldTopOffset;
            clearStackSlots(stackTop, oldTopPtr);
            push(result);

            // Keep at most one buffer. A callback may have returned a larger
            // one already. On errors the local vector releases its arguments.
            args.clear();
            if (args.capacity() > spareBuiltinArgs.capacity()) args.swap(spareBuiltinArgs);
        } catch (const RuntimeError& e) {
            // A native that reports failure through interp.runtimeError() no
            // longer reaches here at all: the dispatch is live, so runtimeError()
            // records the fault and returns, and the native's own `return
            // Value()` brings us back normally. This catch is the backstop for a
            // native that constructs and throws a RuntimeError itself.
            //
            // Either way the fault must NOT be re-thrown. Re-throwing was what
            // made an ordinary defensive helper fatal inside a request handler:
            //   task safe(x) { try { give parse_json(x) } catch (e) { give nil } }
            // parse_json("5") raises "Failed to parse JSON", and the C++ throw
            // could not unwind under the libuv callback, so the process died
            // instead of the EZ catch running.
            if (pendingException.isNil()) {
                pendingException = e.value.isNil() ? Value(e.what()) : e.value;
            }
            running = false;
            return false;
        } catch (const std::exception& e) {
            runtimeError(std::string("Native function error: ") + e.what());
            return false;
        }
        return true;
    }

    if (callee.isBoundMethod()) {
        auto bound = callee.asBoundMethod();
        
        // We need to insert the receiver as the first argument (slot 0),
        // and replace the callee placeholder with the separated method.
        // Current stack: [..., BoundMethod, arg0, arg1, ..., argN-1]
        // Required stack: [..., method,      receiver, arg0, arg1, ..., argN-1]
        
        // dispatchCall takes a uint8_t argCount, so argCount+1 would wrap to 0 at
        // 255 args and silently drop every argument.
        if (argCount >= 255) {
            runtimeError("Too many arguments to method call (max 254)");
            return false;
        }

        // Grow the stack only after validating the argument count.
        push(Value());
        Value* calleePtr = stackTop - argCount - 2;

        // Shift existing arguments to the right
        for (Value* p = stackTop - 1; p > calleePtr + 1; --p) {
            *p = *(p - 1);
        }
        
        // Set method as the new callee, and the receiver as the first argument
        *calleePtr = bound->method;
        *(calleePtr + 1) = bound->receiver;
        
        // Dispatch the pure method with +1 argument count
        bool result = dispatchCall(bound->method, argCount + 1);
        // After recursive dispatch, sync our local-to-run stackTop
        this->stackTop = stackTop; 
        return result;
    }
    
    const auto* closure = std::get_if<Value::ClosureValPtr>(&callee.m_data);
    if (closure || callee.isFunction()) {
        BytecodeFunctionPtr bcFunc;
        if (closure) {
            bcFunc = (*closure)->function;
        } else {
            auto ezFunc = callee.asFunction();
            if (ezFunc) {
                std::shared_lock<std::shared_mutex> lk(globalEnv->registryMutex);
                auto it = globalEnv->compiledFunctionCache.find(ezFunc.get());
                if (it != globalEnv->compiledFunctionCache.end()) {
                    bcFunc = it->second;
                } else {
                    lk.unlock();
                    bcFunc = compileEZFunction(ezFunc.get());
                }
            }
        }

        if (!bcFunc) {
            runtimeError("Function compilation failed");
            return false;
        }

        if (bcFunc->attributes && bcFunc->attributes->removed) {
            runtimeError("task '" + bcFunc->name + "' has been removed: " + bcFunc->attributes->removedMessage);
            return false;
        }

        emitDeclarationWarnings(bcFunc);

        // --- Arity and Variadic handling ---
        if (bcFunc->isVariadic) {
            size_t restIndex = bcFunc->arity > 0 ? bcFunc->arity - 1 : 0;
            auto restArray = std::make_shared<EZArray>();
            if (argCount >= bcFunc->arity) {
                for (size_t i = restIndex; i < argCount; ++i) {
                    restArray->push_back(*(this->stackTop - argCount + i));
                }
                this->stackTop -= (argCount - restIndex);
                argCount = restIndex;
            }
            while (argCount < restIndex) {
                *stackTop++ = Value();
                argCount++;
            }
            *stackTop++ = Value(restArray);
            argCount++;
        } else {
            size_t minArity = (bcFunc->arity > bcFunc->defaultParamCount)
                               ? bcFunc->arity - bcFunc->defaultParamCount : 0;
            
            size_t reportedMinArity = bcFunc->isMethod && minArity > 0 ? minArity - 1 : minArity;
            size_t reportedArgCount = bcFunc->isMethod && argCount > 0 ? argCount - 1 : argCount;
            size_t reportedArity = bcFunc->isMethod && bcFunc->arity > 0 ? bcFunc->arity - 1 : bcFunc->arity;
            
            // The parameter list is the answer to "what should I have passed",
            // so print it rather than only a count. A signature makes the fix
            // obvious; "expected at least 2 args but got 1" does not say which
            // one is missing.
            auto signature = [&]() {
                std::string out = bcFunc->name + "(";
                size_t start = bcFunc->isMethod ? 1 : 0;   // self is not the caller's to pass
                // Unsigned: a defaultParamCount above arity would wrap to a huge
                // number and mark nothing optional, so clamp rather than subtract.
                size_t firstOptional = bcFunc->defaultParamCount >= bcFunc->arity
                                     ? 0 : bcFunc->arity - bcFunc->defaultParamCount;
                for (size_t i = start; i < bcFunc->paramNames.size(); ++i) {
                    if (i > start) out += ", ";
                    out += bcFunc->paramNames[i];
                    if (i >= firstOptional) out += " = ...";
                }
                return out + ")";
            };

            if (argCount < minArity) {
                std::string message = "'" + bcFunc->name + "' needs " +
                    std::to_string(reportedMinArity) +
                    (reportedMinArity == 1 ? " argument" : " arguments") + ", got " +
                    std::to_string(reportedArgCount);
                if (!bcFunc->paramNames.empty()) message += "\n  Signature: " + signature();
                throwException("TypeError", message);
                return false;
            }
            if (argCount > bcFunc->arity) {
                std::string message = "'" + bcFunc->name + "' takes at most " +
                    std::to_string(reportedArity) +
                    (reportedArity == 1 ? " argument" : " arguments") + ", got " +
                    std::to_string(reportedArgCount);
                if (!bcFunc->paramNames.empty()) message += "\n  Signature: " + signature();
                throwException("TypeError", message);
                return false;
            }
        }
        
        if (bcFunc->isAsync && !bypassAsyncCheck) {
            auto ezFut = std::make_shared<EZFuture>();
            ezFut->deferCancellationUntilTaskExit();
            
            // Extract arguments
            std::vector<Value> closedArgs;
            for (int i = 0; i < argCount; ++i) {
                closedArgs.push_back(*(this->stackTop - argCount + i));
            }
            
            // Snapshot VM state needed
            auto globalEnv = this->globalEnv;
            Value closedFunc = callee;
            bool shouldTrace = this->traceExecution;
            
            globalEnv->enableGlobalSlotSynchronization();
            EventLoop::instance().pushTask([ezFut, globalEnv, closedFunc, closedArgs, shouldTrace]() {
                try {
                    auto taskVM = std::make_shared<BytecodeVM>(globalEnv, 8192);
                    taskVM->taskFuture = ezFut;
                    taskVM->traceExecution = shouldTrace;
                    taskVM->isAsyncTask = true;
                    taskVM->push(closedFunc);
                    for (auto& a : closedArgs) taskVM->push(a);
                    
                    if (taskVM->dispatchCall(closedFunc, closedArgs.size(), true)) {
                        taskVM->isYielded = false;
                        taskVM->running = true;
                        taskVM->run(0); // run until completion or yield
                        
                        if (!taskVM->isYielded) {
                            if (taskVM->isExceptionPending || !taskVM->pendingException.isNil()) {
                                std::string errMsg = !taskVM->pendingException.isNil() ? taskVM->pendingException.toString() : "Async task failed with an exception";
                                ezFut->setError(errMsg);
                            } else {
                                Value result = (taskVM->stackTop > taskVM->stack.data()) ? *(taskVM->stackTop - 1) : Value();
                                ezFut->set(result);
                            }
                        }
                        // If yielded, OP_AWAIT inside taskVM handles setting up resumption.
                    } else {
                        // Native async function? (rare)
                        if (!taskVM->running) {
                            ezFut->setError("Async native function failed");
                        } else {
                            Value result = (taskVM->stackTop > taskVM->stack.data()) ? *(taskVM->stackTop - 1) : Value();
                            ezFut->set(result);
                        }
                    }
                } catch (const std::exception& e) {
                    ezFut->setError(e.what());
                }
            });
            
            this->stackTop -= (argCount + 1);
            push(Value::makeFuture(ezFut));
            return false; // Result is already pushed (Future)
        }

        // Each synchronous frame needs its own list of shared capture cells.
        // Async calls above keep the callee and build their frame in the task VM.
        ClosureState cs;
        if (closure) cs.upvalues = (*closure)->upvalues;
        pushCallFrame(std::move(bcFunc), argCount, std::move(cs));
        return true;
    }

    if (callee.isSuper()) {
        auto super_val = callee.asSuper();
        Value initMethod = super_val->parentKlass->methods.count("init")
                         ? super_val->parentKlass->methods.at("init")
                         : Value();
        
        if (initMethod.isNil()) {
            runtimeError("Parent has no 'init' method for super(...) call");
            return false;
        }

        // Scoped to the executing constructor, not to the instance: in a chain
        // three deep each level legitimately calls super() once on the SAME
        // instance, so an instance-wide flag rejected the second level.
        if (!frames.empty()) {
            if (frames.back().superCalled) {
                runtimeError("super() has already been called");
                return false;
            }
            frames.back().superCalled = true;
        }

        // Use BoundMethod to handles self-injection correctly
        Value bound = Value(std::make_shared<EZBoundMethod>(Value(super_val->instance), initMethod));
        *(stackTop - argCount - 1) = bound;
        bool result = dispatchCall(bound, argCount);
        this->stackTop = stackTop;
        return result;
    }

    if (callee.isClass()) {
        auto klass = callee.asClass();
        std::vector<Value> args;
        for (int i = 0; i < argCount; i++) {
            args.push_back(peek(argCount - 1 - i));
        }
        
        // Similar to NativeFunction, we must call instantiate before popping
        // to avoid stack overlap if the constructor is an EZ function.
        Value instance = instantiate(klass, args, 0, "constructor");
        
        stackTop -= argCount + 1; // Pop args and callee
        push(instance);
        return true;
    }

    // Name what was called. The bare form -- "Value is not callable: nil" --
    // says nothing about WHICH call failed, and on a line with three of them
    // the reader has to guess. The compiler recorded the source spelling of
    // every call site, keyed by the offset frame->ip is sitting on right now.
    std::string what = calleeNameAtCallSite(callSiteIp);
    std::string detail;

    if (what.empty()) {
        detail = "cannot call a " + callee.typeName() + " value";
    } else if (callee.isNil()) {
        // By far the commonest case, and the type alone is actively
        // misleading: it reads as "the function returned nil" when what
        // happened is that the name never held a function.
        detail = "'" + what + "' is nil, so it cannot be called";
        if (what.find('.') != std::string::npos) {
            detail += "\n  Hint: check the spelling, and that the object has that method.";
        } else {
            detail += "\n  Hint: '" + what + "' is not defined, or was assigned a"
                      " non-function value that replaced it.";
        }
    } else {
        detail = "'" + what + "' is a " + callee.typeName() + ", not a function";
    }
    throwException("TypeError", detail);
    return false;
}

// The source spelling of the call at `callSiteIp`, or "".
//
// The pointer is the one the call opcode held just past the instruction, which
// is exactly the key the compiler recorded.
std::string BytecodeVM::calleeNameAtCallSite(const uint8_t* callSiteIp) const {
    if (!callSiteIp || frames.empty()) return "";
    const CallFrame& frame = frames.back();
    if (!frame.function || frame.function->callSites.empty()) return "";

    const std::vector<uint8_t>& code = frame.function->chunk.code;
    if (code.empty()) return "";
    const uint8_t* base = code.data();
    // The pointer must belong to THIS frame's code. A mismatch means the call
    // already pushed a frame before failing, and indexing another function's
    // table would name something unrelated.
    if (callSiteIp < base || callSiteIp > base + code.size()) return "";

    uint32_t offset = static_cast<uint32_t>(callSiteIp - base);
    if (const std::string* name = frame.function->calleeNameAt(offset)) return *name;
    return "";
}

void BytecodeVM::pushCallFrame(BytecodeFunctionPtr bcFunc, uint8_t argCount, ClosureState cs) {
    // Enforce maximum call depth to catch unbounded recursion cleanly
    if (frames.size() >= maxFrames) {
        throwException("RecursionError",
            "maximum call depth of " + std::to_string(maxFrames) + " exceeded"
            "\n  Hint: usually a recursive task with no base case, or one whose"
            "\n  base case is never reached.");
        return;
    }

    // Guard the fast-path frame-setup pushes below (which bypass push()'s own
    // bounds check) against overrunning the operand-stack buffer. The caller
    // (CALL/dispatchCall) has already synced this->stackTop, so it reflects the
    // live top here. We must have room for any optional-parameter padding, all
    // local slots, plus the working headroom the function body's expression
    // temporaries will need.
    if (!hasStackHeadroom(bcFunc->localCount + STACK_HEADROOM)) {
        runtimeError("Stack overflow: operand stack exhausted");
        return;
    }

    BytecodeFunction* fn = bcFunc.get();

    // Push nil for any missing optional parameters
    while (argCount < fn->arity) {
        *stackTop++ = Value();
        argCount++;
    }

    Value* slotsBase = stackTop - argCount;
    // Ensure all local slots are reserved (padding for locals beyond parameters)
    while ((stackTop - slotsBase) < (long long)fn->localCount) {
        *stackTop++ = Value();
    }

    this->stackTop = stackTop; // Sync back to member!

    // --- Create Frame in place (no temporary, no copy) ---
    frames.emplace_back();
    CallFrame& newFrame = frames.back();
    newFrame.function   = std::move(bcFunc);
    newFrame.ip         = fn->chunk.code.data();
    newFrame.slots      = slotsBase;
    newFrame.line       = 0;
    newFrame.localCount = fn->localCount;
    frameUpvalues.push_back(std::move(cs));
}

// ============================================================================

void BytecodeVM::push(const Value& value) {
    if (stackTop >= stack.data() + stackMax) {
        runtimeError("Stack overflow");
        throw std::runtime_error("Stack overflow");
    }
    *stackTop++ = value;
}

Value BytecodeVM::pop() {
    if (stackTop <= stack.data()) {
        runtimeError("Stack underflow");
        throw std::runtime_error("Stack underflow");
    }
    --stackTop;
    Value v = std::move(*stackTop);
    *stackTop = Value(); // release the vacated slot's reference (see clearStackSlots)
    return v;
}

Value& BytecodeVM::peek(int distance) {
    return stackTop[-1 - distance];
}

void BytecodeVM::popN(size_t count) {
    while (count-- > 0) {
        --stackTop;
        *stackTop = Value(); // release each vacated slot's reference
    }
}

// ============================================================================
// Upvalue Handling
// ============================================================================

std::shared_ptr<UpvalueObj> BytecodeVM::captureUpvalue(Value* local) {
    // Walk the open upvalue list to find an existing capture
    std::shared_ptr<UpvalueObj> prev = nullptr;
    std::shared_ptr<UpvalueObj> cur  = openUpvalues;
    while (cur != nullptr && cur->location.load() > local) {
        prev = cur;
        cur  = cur->next;
    }
    if (cur != nullptr && cur->location.load() == local) return cur;

    // Create a new open upvalue, co-owned by the open list (and, once the
    // CLOSURE opcode stores it, by the closure).
    auto uv = std::make_shared<UpvalueObj>();
    uv->location.store(local);
    uv->next = cur;
    if (prev == nullptr) openUpvalues = uv;
    else prev->next = uv;
    return uv;
}

void BytecodeVM::doAdd() {
    Value b = pop(), a = pop();
    if (a.isInteger() && b.isInteger()) { push(Value(wrapAdd(a.asInteger(), b.asInteger()))); return; }
    if (a.isNumber()  && b.isNumber())  { push(Value(a.asFloat()   + b.asFloat()));   return; }
    if (a.isString() && b.isString()) {
        // `s = s + s` in a loop doubles the length every iteration -- a left
        // shift by one bit. A plain `la + lb` silently overflows size_t after
        // ~64 doublings and wraps to a small, WRONG length (often 0), while
        // the node itself is still built for O(1) cost either way (left/right
        // just alias the previous Value, no bytes copied). flattenConcatString()
        // later trusts that wrong length to size() its output buffer and then
        // memcpy()s the real (much larger) contents into it -- an out-of-bounds
        // write, which is what actually crashes, not the concatenation itself.
        // Same class of bug doMultiply() already guards against for `str * N`.
        size_t la = a.stringLength(), lb = b.stringLength();
        static constexpr size_t kMaxStringBytes = 1ULL << 32; // 4 GiB, generous but finite
        if (lb > kMaxStringBytes || la > kMaxStringBytes - lb) {
            runtimeError("String concatenation result too large");
            return;
        }
        auto cs = std::make_shared<EZConcatString>();
        cs->left = a;
        cs->right = b;
        cs->length = la + lb;
        push(Value(cs));
        return;
    }
    if (a.isString()  || b.isString())  {
        // Was a.toString() + b.toString() -- the raw C++ method, which
        // never dispatches to a defined toString() method (see
        // BytecodeVM::stringify(), which now does). "caught: " + e on an
        // exception instance printed "caught: <instance>" even after
        // stringify()/str() and PRINT_STR/out were fixed to show the
        // actual message, since this concatenation path never went
        // through either of them.
        push(Value(stringify(a) + stringify(b)));
        return;
    }
    if (a.isArray()   && b.isArray()) {
        auto res = a.asArray().getElementsCopy();
        for (const Value& v : b.asArray().getElementsCopy()) res.push_back(v);
        push(Value::makeArrayCopy(res));
        return;
    }
    runtimeError("'+' operands must be numbers, strings, or arrays");
}

void BytecodeVM::doSubtract() {
    Value b = pop(), a = pop();
    if (a.isInteger() && b.isInteger()) { push(Value(wrapSub(a.asInteger(), b.asInteger()))); return; }
    if (a.isNumber()  && b.isNumber())  { push(Value(a.asFloat()   - b.asFloat()));   return; }
    runtimeError("'-' operands must be numbers");
}

void BytecodeVM::doMultiply() {
    Value b = pop(), a = pop();
    if (a.isInteger() && b.isInteger()) { push(Value(wrapMul(a.asInteger(), b.asInteger()))); return; }
    if (a.isNumber()  && b.isNumber())  { push(Value(a.asFloat()   * b.asFloat()));   return; }
    // "str" * N  repetition
    if (a.isString() && b.isInteger()) {
        long long count = b.asInteger();
        if (count < 0) { runtimeError("String repeat count must not be negative"); return; }
        // Refuse absurd repetitions rather than trying to allocate them.
        const long long kMaxRepeatBytes = 64LL * 1024 * 1024;
        long long unit = (long long)a.stringLength();
        if (unit > 0 && count > kMaxRepeatBytes / unit) {
            runtimeError("String repeat result too large");
            return;
        }
        std::string result;
        result.reserve((size_t)(unit * count));
        std::string s = a.asString();
        for (long long i = 0; i < count; i++) result += s;
        push(Value(result));
        return;
    }
    runtimeError("'*' operands must be numbers");
}

void BytecodeVM::doDivide() {
    Value b = pop(), a = pop();
    if (b.isInteger() && b.asInteger() == 0) { throwException("ZeroDivisionError", "division by zero"); return; }
    if (b.isFloat()   && b.asFloat()   == 0) { throwException("ZeroDivisionError", "division by zero"); return; }
    if (a.isInteger() && b.isInteger()) {
        long long ai = a.asInteger();
        long long bi = b.asInteger();
        if (ai == std::numeric_limits<long long>::min() && bi == -1) {
            push(Value(static_cast<double>(ai) / static_cast<double>(bi)));
            return;
        }
        if (ai % bi == 0) {
            push(Value(ai / bi));
        } else {
            push(Value(static_cast<double>(ai) / static_cast<double>(bi)));
        }
        return;
    }
    if (a.isNumber()  && b.isNumber())  { push(Value(a.asFloat()   / b.asFloat()));   return; }
    runtimeError("'/' operands must be numbers");
}

void BytecodeVM::doModulo() {
    Value b = pop(), a = pop();
    if (a.isInteger() && b.isInteger()) {
        if (b.asInteger() == 0) { throwException("ZeroDivisionError", "modulo by zero"); return; }
        if (a.asInteger() == std::numeric_limits<long long>::min() && b.asInteger() == -1) {
            push(Value(0LL));
            return;
        }
        push(Value(a.asInteger() % b.asInteger()));
        return;
    }
    if (a.isNumber() && b.isNumber()) {
        push(Value(std::fmod(a.asFloat(), b.asFloat())));
        return;
    }
    runtimeError("'%' operands must be numbers");
}

void BytecodeVM::doPower() {
    Value b = pop(), a = pop();
    // Wrapping square-and-multiply for integer bases with non-negative exponents,
    // consistent with the language's defined-wrap integer semantics.
    if (a.isInteger() && b.isInteger() && b.asInteger() >= 0) {
        long long base = a.asInteger();
        long long exp = b.asInteger();
        long long result = 1;
        while (exp > 0) {
            if (exp % 2 == 1) result = wrapMul(result, base);
            exp /= 2;
            if (exp > 0) base = wrapMul(base, base);
        }
        push(Value(result));
        return;
    }
    if (a.isNumber() && b.isNumber()) {
        push(Value(std::pow(a.asFloat(), b.asFloat())));
        return;
    }
    runtimeError("'**' operands must be numbers");
}

void BytecodeVM::doNegate() {
    Value a = pop();
    // -LLONG_MIN is not representable (UB); wrapNeg gives the defined
    // two's-complement result, consistent with the language's wrapping integers.
    if (a.isInteger()) { push(Value(wrapNeg(a.asInteger()))); return; }
    if (a.isFloat())   { push(Value(-a.asFloat()));   return; }
    runtimeError("Negation operand must be a number");
}

void BytecodeVM::doBitwiseAnd() {
    Value b = pop(), a = pop();
    if (a.isNumber() && b.isNumber()) { push(Value(a.asInteger() & b.asInteger())); return; }
    runtimeError("'&' operands must be numbers");
}
void BytecodeVM::doBitwiseOr() {
    Value b = pop(), a = pop();
    if (a.isNumber() && b.isNumber()) { push(Value(a.asInteger() | b.asInteger())); return; }
    runtimeError("'|' operands must be numbers");
}
void BytecodeVM::doBitwiseXor() {
    Value b = pop(), a = pop();
    if (a.isNumber() && b.isNumber()) { push(Value(a.asInteger() ^ b.asInteger())); return; }
    runtimeError("'^' operands must be numbers");
}
void BytecodeVM::doBitwiseNot() {
    Value a = pop();
    if (a.isNumber()) { push(Value(~a.asInteger())); return; }
    runtimeError("'~' operand must be a number");
}
void BytecodeVM::doShiftLeft() {
    Value b = pop(), a = pop();
    if (a.isNumber() && b.isNumber()) {
        // A shift count outside [0,63] is undefined behaviour, as is left-shifting
        // a negative value; reject the former and shift as unsigned for the latter.
        long long shift = b.asInteger();
        if (shift < 0 || shift > 63) { throwException("ValueError", "a shift amount must be between 0 and 63"); return; }
        unsigned long long ua = (unsigned long long)a.asInteger();
        push(Value((long long)(ua << shift)));
        return;
    }
    runtimeError("'<<' operands must be numbers");
}
void BytecodeVM::doShiftRight() {
    Value b = pop(), a = pop();
    if (a.isNumber() && b.isNumber()) {
        long long shift = b.asInteger();
        if (shift < 0 || shift > 63) { throwException("ValueError", "a shift amount must be between 0 and 63"); return; }
        push(Value(a.asInteger() >> shift));
        return;
    }
    runtimeError("'>>' operands must be numbers");
}

void BytecodeVM::guardedHelper(void (BytecodeVM::*fn)()) {
    // The helper runs inside run()'s dispatch, so runtimeError() already records
    // faults as running=false + pendingException and returns rather than
    // throwing -- see dispatchDepth_ in BytecodeVM.h. The DISPATCH macro's
    // `running` check then routes to handle_vm_fault.
    //
    // The try/catch is a backstop for a C++ exception raised by something that
    // does NOT go through runtimeError (std::bad_alloc, a throwing std:: call in
    // a helper). The normal fault path raises nothing to catch.
    try {
        (this->*fn)();
    } catch (const RuntimeError& e) {
        if (pendingException.isNil()) {
            pendingException = e.value.isNil() ? Value(e.what()) : e.value;
        }
        running = false;
    } catch (const std::exception& e) {
        if (pendingException.isNil()) pendingException = Value(std::string(e.what()));
        running = false;
    }
}

void BytecodeVM::doIndexGet() {
    Value idx = pop();
    Value obj = pop();
    // Sequence types require a numeric index. Without this check asInteger() on a
    // nil/string/object index logs to stderr and throws bad_variant_access rather
    // than producing a clean, catchable EZ error.
    if ((obj.isArray() || obj.isTuple() || obj.isString() || obj.isBuffer()) && !idx.isNumber()) {
        throwException("TypeError",
            "an array index must be a number, got a " + idx.typeName() + " value");
        return;
    }
    if (obj.isArray()) {
        const long long i = idx.asInteger();
        Value item;
        size_t length;
        // Negative indices convert to large unsigned offsets and miss too.
        if (!obj.asArray().tryGet(static_cast<uint64_t>(i), item, &length)) {
            checkBounds(i, length, "array");
            return;
        }
        push(item);
    } else if (obj.isTuple()) {
        auto& tup = obj.asTuple();
        long long i = idx.asInteger();
        if (!checkBounds(i, tup.size(), "tuple")) return;
        push(tup[i]);
    } else if (obj.isString()) {
        const std::string& s = obj.asString();
        long long i = idx.asInteger();
        size_t charLen = ez_utf8::lengthChars(s);
        if (!checkBounds(i, charLen, "string")) return;
        
        // Find the byte offset of the character
        size_t byteOffset = ez_utf8::charOffsetToByteOffset(s, i);
        
        // Find how many bytes this character uses
        size_t n = ez_utf8::seqLen((unsigned char)s[byteOffset]);
        if (!ez_utf8::validAt(s, byteOffset, n)) n = 1;
        
        push(Value(s.substr(byteOffset, n)));
    } else if (obj.isDictionary()) {
        if (!idx.isString() && !idx.isNumber() && !idx.isBool()) {
            throwException("TypeError", "Dictionary key must be a string, number, or bool, got " + idx.typeName());
            return;
        }
        // obj and idx own the dictionary and key through the locked lookup.
        // Reuse stored strings without copying their bytes or allocating a key.
        const auto& dict = obj.asDictionary();
        if (const auto* key = std::get_if<Value::StringPtr>(&idx.m_data)) {
            push(dict.get(**key));
        } else if (idx.type() == ValueType::CONCAT_STRING) {
            push(dict.get(*idx.asStringPtr()));
        } else {
            // Inline strings and numeric/boolean keys need a std::string.
            push(dict.get(idx.toString()));
        }
    } else if (obj.isBuffer()) {
        auto& buf = obj.asBuffer();
        long long i = idx.asInteger();
        if (!checkBounds(i, buf.size(), "buffer")) return;
        push(Value((long long)buf[i]));
    } else {
        throwException("TypeError",
            "a " + obj.typeName() + " value cannot be indexed"
            "\n  Hint: [] works on arrays, dictionaries, strings and buffers.");
    }
}

void BytecodeVM::doIndexSet() {
    Value val = pop();
    Value idx = pop();
    Value obj = pop();
    if ((obj.isArray() || obj.isBuffer()) && !idx.isNumber()) {
        throwException("TypeError",
            "an array index must be a number, got a " + idx.typeName() + " value");
        return;
    }
    if (obj.isArray()) {
        auto& arr = obj.asArray();
        long long i = idx.asInteger();
        if (i < 0) { runtimeError("Array index out of bounds"); return; }
        // Assigning far past the end would silently allocate a huge array.
        const long long kMaxGrow = 64LL * 1024 * 1024;
        if (i >= kMaxGrow) { runtimeError("Array index too large"); return; }
        if (i >= (long long)arr.size()) arr.resize(i + 1);
        arr.set(i, val);
    } else if (obj.isDictionary()) {
        if (!idx.isString() && !idx.isNumber() && !idx.isBool()) {
            runtimeError("Dictionary key must be a string, number, or bool, got " + idx.typeName());
            return;
        }
        auto dictPtr = obj.asDictionaryPtr();
        dictPtr->set(idx.toString(), val);
    } else if (obj.isBuffer()) {
        auto& buf = obj.asBuffer();
        long long i = idx.asInteger();
        if (!checkBounds(i, buf.size(), "buffer")) return;
        if (!val.isNumber()) { runtimeError("Buffer value must be a number, got " + val.typeName()); return; }
        buf[i] = (uint8_t)val.asInteger();
    } else {
        runtimeError("Cannot set index on " + obj.typeName());
    }
    push(val);
}

// ============================================================================
// Comparisons
// ============================================================================

void BytecodeVM::doEqual()    { Value b=pop(),a=pop(); push(Value(a.equals(b))); }
void BytecodeVM::doNotEqual() { Value b=pop(),a=pop(); push(Value(!a.equals(b))); }

void BytecodeVM::doLess() {
    Value b = pop(), a = pop();
    if (a.isInteger() && b.isInteger()) { push(Value(a.asInteger() < b.asInteger())); return; }
    if (a.isNumber()  && b.isNumber())  { push(Value(a.asFloat()   < b.asFloat()));   return; }
    if (a.isString()  && b.isString())  { push(Value(a.asString()  < b.asString()));  return; }
    runtimeError("'<' operands must be numbers or strings");
}
void BytecodeVM::doLessEq() {
    Value b = pop(), a = pop();
    if (a.isInteger() && b.isInteger()) { push(Value(a.asInteger() <= b.asInteger())); return; }
    if (a.isNumber()  && b.isNumber())  { push(Value(a.asFloat()   <= b.asFloat()));   return; }
    if (a.isString()  && b.isString())  { push(Value(a.asString()  <= b.asString()));  return; }
    runtimeError("'<=' operands must be numbers or strings");
}
void BytecodeVM::doGreater() {
    Value b = pop(), a = pop();
    if (a.isInteger() && b.isInteger()) { push(Value(a.asInteger() > b.asInteger())); return; }
    if (a.isNumber()  && b.isNumber())  { push(Value(a.asFloat()   > b.asFloat()));   return; }
    if (a.isString()  && b.isString())  { push(Value(a.asString()  > b.asString()));  return; }
    runtimeError("'>' operands must be numbers or strings");
}
void BytecodeVM::doGreaterEq() {
    Value b = pop(), a = pop();
    if (a.isInteger() && b.isInteger()) { push(Value(a.asInteger() >= b.asInteger())); return; }
    if (a.isNumber()  && b.isNumber())  { push(Value(a.asFloat()   >= b.asFloat()));   return; }
    if (a.isString()  && b.isString())  { push(Value(a.asString()  >= b.asString()));  return; }
    runtimeError("'>=' operands must be numbers or strings");
}
void BytecodeVM::doNot() { push(Value(!pop().isTruthy())); }

// ============================================================================
// Error Handling
// ============================================================================
