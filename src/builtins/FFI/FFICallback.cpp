#include "FFIInternal.h"
#include <cstring>
#include <exception>
#include <list>

// ============================================================================
// Native -> EZ callbacks. os_ffi_create_callback compiles an EZ function into a
// libffi closure so native code can call back into the interpreter, plus the
// Win32 window-procedure trampoline the GUI layer routes messages through.
//
// A callback stays alive until os_ffi_free_callback releases it.
// ============================================================================

struct CallbackClosure {
    ffi_closure* closure;
    ffi_cif cif;
    std::vector<ffi_type*> argTypes;
    Value ezFunction;
    RuntimeContext* interp;
    std::vector<std::string> sigTypes;
    std::string retType;
    size_t activeCalls = 0;
    std::list<std::string> callbackReturnStrings;
};

static std::unordered_map<void*, CallbackClosure*> g_callbacks;
static std::unordered_map<void*, CallbackClosure*> g_callbacksByData;
static std::mutex g_callbacksMutex;

void ffiGetCallbackStats(size_t& callbackCount, size_t& activeCallCount) {
    std::lock_guard<std::mutex> lock(g_callbacksMutex);
    callbackCount = g_callbacks.size();
    activeCallCount = 0;
    for (const auto& callback : g_callbacks) {
        if (callback.second->activeCalls >
            std::numeric_limits<size_t>::max() - activeCallCount) {
            activeCallCount = std::numeric_limits<size_t>::max();
            break;
        }
        activeCallCount += callback.second->activeCalls;
    }
}

// Capture the main thread ID when the application loads this translation unit
static std::thread::id g_mainThreadId = std::this_thread::get_id();

static ffi_type* ffiCallbackArgumentType(const std::string& type) {
    if (type == "int" || type == "i32") return &ffi_type_sint32;
    if (type == "i64") return &ffi_type_sint64;
    if (type == "u64") return &ffi_type_uint64;
    if (type == "i8") return &ffi_type_sint8;
    if (type == "u8") return &ffi_type_uint8;
    if (type == "i16") return &ffi_type_sint16;
    if (type == "u16") return &ffi_type_uint16;
    if (type == "u32") return &ffi_type_uint32;
    if (type == "f32" || type == "float") return &ffi_type_float;
    if (type == "f64" || type == "double") return &ffi_type_double;
    if (type == "ptr" || type == "string") return &ffi_type_pointer;
    return nullptr;
}

static ffi_type* ffiCallbackReturnType(const std::string& type) {
    if (type == "void") return &ffi_type_void;
    if (type == "int" || type == "i32") return &ffi_type_sint32;
    if (type == "i64") return &ffi_type_sint64;
    if (type == "u64") return &ffi_type_uint64;
    if (type == "i8") return &ffi_type_sint8;
    if (type == "u8") return &ffi_type_uint8;
    if (type == "i16") return &ffi_type_sint16;
    if (type == "u16") return &ffi_type_uint16;
    if (type == "u32") return &ffi_type_uint32;
    if (type == "f32" || type == "float") return &ffi_type_float;
    if (type == "f64" || type == "double") return &ffi_type_double;
    if (type == "ptr" || type == "string") return &ffi_type_pointer;
    return nullptr;
}

static CallbackClosure* acquireCallback(void* userData) {
    std::lock_guard<std::mutex> lock(g_callbacksMutex);
    auto it = g_callbacksByData.find(userData);
    if (it == g_callbacksByData.end()) return nullptr;
    ++it->second->activeCalls;
    return it->second;
}

static void releaseCallback(CallbackClosure* callback) {
    std::lock_guard<std::mutex> lock(g_callbacksMutex);
    if (callback->activeCalls > 0) --callback->activeCalls;
}

static void setCallbackDefaultResult(ffi_cif* cif, void* ret) {
    if (cif && cif->rtype && ret && cif->rtype->size != 0) {
        std::memset(ret, 0, cif->rtype->size);
    }
}

static void ffi_callback_dispatcher(ffi_cif* cif, void* ret, void** args, void* user_data) {
    setCallbackDefaultResult(cif, ret);
    CallbackClosure* cb = acquireCallback(user_data);
    if (!cb) return;
    struct InvocationGuard {
        CallbackClosure* callback;
        ~InvocationGuard() { releaseCallback(callback); }
    } invocationGuard{cb};
    if (!cb->interp) return;

    try {
        std::vector<Value> ezArgs;
        for (size_t i = 0; i < cb->sigTypes.size(); ++i) {
            const std::string& type = cb->sigTypes[i];
            if (type == "ptr") {
                ezArgs.push_back(Value(static_cast<long long>(
                    reinterpret_cast<uintptr_t>(*(void**)args[i]))));
            } else if (type == "int" || type == "i32") {
                ezArgs.push_back(Value(static_cast<long long>(*(int32_t*)args[i])));
            } else if (type == "i64" || type == "u64") {
                long long val = *(long long*)args[i];
                ezArgs.push_back(Value(val));
            } else if (type == "i8") {
                ezArgs.push_back(Value((long long)*(int8_t*)args[i]));
            } else if (type == "u8") {
                ezArgs.push_back(Value((long long)*(uint8_t*)args[i]));
            } else if (type == "i16") {
                ezArgs.push_back(Value((long long)*(int16_t*)args[i]));
            } else if (type == "u16") {
                ezArgs.push_back(Value((long long)*(uint16_t*)args[i]));
            } else if (type == "u32") {
                long long val = *(uint32_t*)args[i];
                ezArgs.push_back(Value(val));
            } else if (type == "float" || type == "f32") {
                double val = *(float*)args[i];
                ezArgs.push_back(Value(val));
            } else if (type == "double" || type == "f64") {
                double val = *(double*)args[i];
                ezArgs.push_back(Value(val));
            } else if (type == "string") {
                const char* str = *(const char**)args[i];
                ezArgs.push_back(str ? Value(std::string(str)) : Value(""));
            } else {
                ezArgs.push_back(Value((long long)*(intptr_t*)args[i]));
            }
        }

        Value result;
        if (std::this_thread::get_id() == g_mainThreadId) {
            result = cb->interp->callFunction(cb->ezFunction, ezArgs, 0, "ffi_callback");
        } else {
            std::promise<Value> p;
            auto f = p.get_future();
            EventLoop::instance().pushTask([cb, ezArgs, &p]() {
                try {
                    p.set_value(cb->interp->callFunction(cb->ezFunction, ezArgs, 0, "ffi_callback"));
                } catch (...) {
                    p.set_exception(std::current_exception());
                }
            });
            result = f.get();
        }

        if (cb->retType == "ptr") {
            *(void**)ret = result.isFFIPointer()
                               ? reinterpret_cast<void*>(result.asFFIPointer()->address)
                           : result.isNumber() ? reinterpret_cast<void*>(ffiPointerAddress(result))
                                               : nullptr;
        } else if (cb->retType == "int" || cb->retType == "i32") {
            *(ffi_sarg*)ret = result.isNumber() ? (int32_t)result.asNumber() : 0;
        } else if (cb->retType == "i64" || cb->retType == "u64") {
            *(long long*)ret = result.isNumber() ? (long long)result.asNumber() : 0;
        } else if (cb->retType == "i8") {
            *(ffi_sarg*)ret = result.isNumber() ? (int8_t)result.asNumber() : 0;
        } else if (cb->retType == "u8") {
            *(ffi_arg*)ret = result.isNumber() ? (uint8_t)result.asNumber() : 0;
        } else if (cb->retType == "i16") {
            *(ffi_sarg*)ret = result.isNumber() ? (int16_t)result.asNumber() : 0;
        } else if (cb->retType == "u16") {
            *(ffi_arg*)ret = result.isNumber() ? (uint16_t)result.asNumber() : 0;
        } else if (cb->retType == "u32") {
            *(ffi_arg*)ret = result.isNumber() ? (uint32_t)result.asNumber() : 0;
        } else if (cb->retType == "float" || cb->retType == "f32") {
            *(float*)ret = result.isNumber() ? (float)result.asFloat() : 0.0f;
        } else if (cb->retType == "double" || cb->retType == "f64") {
            *(double*)ret = result.isNumber() ? result.asFloat() : 0.0;
        } else if (cb->retType == "string") {
            if (result.isNil()) {
                *(const char**)ret = nullptr;
            } else {
                std::string text = result.toString();
                std::lock_guard<std::mutex> lock(g_callbacksMutex);
                cb->callbackReturnStrings.push_back(std::move(text));
                *(const char**)ret = cb->callbackReturnStrings.back().c_str();
            }
        } else if (cb->retType == "void") {
            // do nothing
        }
    } catch (const std::exception& error) {
        std::cerr << "[FFI callback] " << error.what() << std::endl;
        setCallbackDefaultResult(cif, ret);
    } catch (...) {
        std::cerr << "[FFI callback] unknown exception" << std::endl;
        setCallbackDefaultResult(cif, ret);
    }
}

#ifdef _WIN32
static LRESULT CALLBACK EZ_ProxyWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    // Only redirect SENT messages (WM_COMMAND, WM_NOTIFY)
    // Redirect with 0x8000 offset to avoid infinite loop when DispatchMessage calls this proxy
    if (msg == WM_COMMAND || msg == WM_NOTIFY) {
        PostMessage(hwnd, msg + 0x8000, wParam, lParam);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}
#endif

void registerFFICallback(RuntimeContext& interp) {
    interp.defineGlobal("os_get_proxy_wndproc", Value::makeNativeFunction("os_get_proxy_wndproc", 0,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
#ifdef _WIN32
            return Value((long long)(uintptr_t)EZ_ProxyWndProc);
#else
            return Value(0LL);
#endif
        }));


    interp.defineGlobal("os_ffi_create_callback", Value::makeNativeFunction("os_ffi_create_callback", 3,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!args[0].isArray() || !args[1].isString() || !args[2].isCallable()) {
                interp.runtimeError("os_ffi_create_callback expects (signatureArray, returnType, callable)", 0, "");
                return Value();
            }
            interp.getGlobalEnv()->enableGlobalSlotSynchronization();
            std::vector<std::string> sigTypes;
            std::vector<ffi_type*> argTypes;
            for (const auto& value : args[0].asArray().getElementsCopy()) {
                if (!value.isString()) {
                    interp.runtimeError("os_ffi_create_callback: signature entries must be strings", 0, "");
                    return Value();
                }
                std::string typeName = value.asString();
                ffi_type* type = ffiCallbackArgumentType(typeName);
                if (!type) {
                    interp.runtimeError("os_ffi_create_callback: unsupported argument type '" + typeName + "'", 0, "");
                    return Value();
                }
                sigTypes.push_back(std::move(typeName));
                argTypes.push_back(type);
            }
            std::string retType = args[1].asString();
            ffi_type* ffiRetType = ffiCallbackReturnType(retType);
            if (!ffiRetType) {
                interp.runtimeError("os_ffi_create_callback: unsupported return type '" + retType + "'", 0, "");
                return Value();
            }

            CallbackClosure* cb = new CallbackClosure();
            cb->ezFunction = args[2];
            cb->interp = &interp;
            cb->argTypes = std::move(argTypes);
            cb->sigTypes = std::move(sigTypes);
            cb->retType = retType;

            if (ffi_prep_cif(&cb->cif, FFI_DEFAULT_ABI, cb->argTypes.size(), ffiRetType, cb->argTypes.data()) != FFI_OK) {
                delete cb;
                interp.runtimeError("ffi_prep_cif failed", 0, "");
                return Value();
            }

            void* bound_ptr = nullptr;
            cb->closure = (ffi_closure*)ffi_closure_alloc(sizeof(ffi_closure), &bound_ptr);
            if (!cb->closure) {
                delete cb;
                interp.runtimeError("ffi_closure_alloc failed", 0, "");
                return Value();
            }

            if (ffi_prep_closure_loc(cb->closure, &cb->cif, ffi_callback_dispatcher, cb, bound_ptr) != FFI_OK) {
                ffi_closure_free(cb->closure);
                delete cb;
                interp.runtimeError("ffi_prep_closure_loc failed", 0, "");
                return Value();
            }

            {
                std::lock_guard<std::mutex> lock(g_callbacksMutex);
                g_callbacks[bound_ptr] = cb;
                g_callbacksByData[cb] = cb;
            }

            return Value((long long)(intptr_t)bound_ptr);
        }));


    interp.defineGlobal("os_ffi_free_callback", Value::makeNativeFunction("os_ffi_free_callback", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!ffiIsPointerValue(args[0])) {
                interp.runtimeError("os_ffi_free_callback expects a pointer or numeric address", 0, "");
                return Value();
            }
            void* ptr = reinterpret_cast<void*>(ffiPointerAddress(args[0]));
            CallbackClosure* callback = nullptr;
            {
                std::lock_guard<std::mutex> lock(g_callbacksMutex);
                auto it = g_callbacks.find(ptr);
                if (it == g_callbacks.end()) return Value();
                if (it->second->activeCalls != 0) {
                    callback = nullptr;
                } else {
                    callback = it->second;
                    g_callbacksByData.erase(callback);
                    g_callbacks.erase(it);
                }
            }
            if (!callback) {
                interp.runtimeError("os_ffi_free_callback: callback is executing; stop native calls and retry after they finish", 0, "");
                return Value();
            }
            ffi_closure_free(callback->closure);
            delete callback;
            return Value();
        }));

    // ── Production-ready additions ────────────────────────────────────────────

    // Bounded C-string read: stops at NUL or maxlen bytes, whichever comes first.
    // Prevents runaway reads on un-terminated foreign strings.

    interp.defineGlobal("os_is_callback", Value::makeNativeFunction("os_is_callback", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!ffiIsPointerValue(args[0])) return Value(false);
            void* ptr = reinterpret_cast<void*>(ffiPointerAddress(args[0]));
            std::lock_guard<std::mutex> lock(g_callbacksMutex);
            return Value(g_callbacks.count(ptr) > 0);
        }));

    // os_call_sig_arr(funcPtr, retType, sigArray, argsArray)
    // Fully variadic os_call_sig variant: takes user args as an EZ array so
    // there is no N-argument limit at the EZ library level.
}
