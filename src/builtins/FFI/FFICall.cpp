#include "FFIInternal.h"
#include "runtime/SecurityPolicy.h"
#include "utils/DllResolver.h"
#include <filesystem>
#include <cmath>
#include <limits>

// ============================================================================
// Loading libraries and calling into them.
//
// os_call passes every argument in an integer/pointer register and so cannot
// pass a real float or double; os_call_sig takes per-argument types and can.
// os_call_sig_arr is the same with the arguments as an array, lifting the
// fixed argument-count ceiling.
//
// Cross-platform: the helper functions (type mapping, marshalling, return
// reading) use only libffi types and are fully portable. Only library loading
// (LoadLibrary vs dlopen) and the crash guard inside ffi_call_helper have
// platform-specific branches.
// ============================================================================

// Map an EZ FFI type name to the libffi type used for a RETURN value.
//
// Getting this right is what lets libffi widen a sub-register return correctly.
// A C function that returns a 32-bit int leaves the upper 32 bits of the return
// register undefined, so reading the result as 64 bits gives garbage -- e.g. a
// returned -7 read back as 4294967289. Told the true type (ffi_type_sint32),
// libffi sign-extends it to the register width and the read is correct. Unsigned
// types are zero-extended. "int" remains a signed 64-bit return alias for
// backward compatibility; unknown names are rejected instead of guessed.
static bool ffiReturnType(const std::string& t, ffi_type*& type) {
    if (t == "void")                 type = &ffi_type_void;
    // "float" means a 64-bit double here: EZ's number type IS a double, and the
    // FFI convention (and every existing caller, e.g. lib/db.ez reading
    // sqlite3_column_double as "float") has always treated it that way. Only the
    // explicit "f32" is a 32-bit C float.
    else if (t == "f32")             type = &ffi_type_float;
    else if (t == "float" || t == "double" || t == "f64") type = &ffi_type_double;
    else if (t == "i8")              type = &ffi_type_sint8;
    else if (t == "u8")              type = &ffi_type_uint8;
    else if (t == "i16")             type = &ffi_type_sint16;
    else if (t == "u16")             type = &ffi_type_uint16;
    else if (t == "i32")             type = &ffi_type_sint32;
    else if (t == "u32")             type = &ffi_type_uint32;
    else if (t == "u64")             type = &ffi_type_uint64;
    else if (t == "ptr" || t == "string") type = &ffi_type_pointer;
    else if (t == "int" || t == "i64") type = &ffi_type_sint64;
    else return false;
    return true;
}

enum class FfiArgKind { I8, U8, I16, U16, I32, U32, I64, U64, F32, F64, PTR, STRING };

static bool ffiArgumentType(const std::string& name, ffi_type*& type, FfiArgKind& kind) {
    if (name == "i8") { type = &ffi_type_sint8; kind = FfiArgKind::I8; }
    else if (name == "u8") { type = &ffi_type_uint8; kind = FfiArgKind::U8; }
    else if (name == "i16") { type = &ffi_type_sint16; kind = FfiArgKind::I16; }
    else if (name == "u16") { type = &ffi_type_uint16; kind = FfiArgKind::U16; }
    else if (name == "i32" || name == "int") { type = &ffi_type_sint32; kind = FfiArgKind::I32; }
    else if (name == "u32") { type = &ffi_type_uint32; kind = FfiArgKind::U32; }
    else if (name == "i64") { type = &ffi_type_sint64; kind = FfiArgKind::I64; }
    else if (name == "u64") { type = &ffi_type_uint64; kind = FfiArgKind::U64; }
    else if (name == "f32") { type = &ffi_type_float; kind = FfiArgKind::F32; }
    else if (name == "float" || name == "double" || name == "f64") { type = &ffi_type_double; kind = FfiArgKind::F64; }
    else if (name == "ptr") { type = &ffi_type_pointer; kind = FfiArgKind::PTR; }
    else if (name == "string") { type = &ffi_type_pointer; kind = FfiArgKind::STRING; }
    else return false;
    return true;
}

// The register-sized buffer a libffi call writes its return value into. libffi
// widens every integer return to at least ffi_arg (8 bytes on x64) with the
// correct sign/zero extension for the ffi_type, so the integer members read back
// directly. float/double are stored at their own width.
union FfiRet { intptr_t i; uint64_t u; double d; float f; };
union FfiArgSlot {
    int8_t i8; uint8_t u8;
    int16_t i16; uint16_t u16;
    int32_t i32; uint32_t u32;
    int64_t i64; uint64_t u64;
    float f32; double f64;
    void* ptr;
};

static bool ffiIntegerValue(const Value& value, int64_t& result) {
    if (value.isInteger()) {
        result = value.asInteger();
        return true;
    }
    if (value.isBool()) {
        result = value.asBool() ? 1 : 0;
        return true;
    }
    if (!value.isFloat()) return false;
    const double number = value.asFloat();
    if (!std::isfinite(number) || std::trunc(number) != number ||
        number < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
        number >= -static_cast<double>(std::numeric_limits<int64_t>::min())) {
        return false;
    }
    result = static_cast<int64_t>(number);
    return true;
}

static bool ffiStoreArgument(const Value& value, FfiArgKind kind, FfiArgSlot& slot,
                             std::string& tempString) {
    int64_t integer = 0;
    switch (kind) {
        case FfiArgKind::I8:
            if (!ffiIntegerValue(value, integer) || integer < INT8_MIN || integer > INT8_MAX) return false;
            slot.i8 = static_cast<int8_t>(integer); return true;
        case FfiArgKind::U8:
            if (!ffiIntegerValue(value, integer) || integer < 0 || integer > UINT8_MAX) return false;
            slot.u8 = static_cast<uint8_t>(integer); return true;
        case FfiArgKind::I16:
            if (!ffiIntegerValue(value, integer) || integer < INT16_MIN || integer > INT16_MAX) return false;
            slot.i16 = static_cast<int16_t>(integer); return true;
        case FfiArgKind::U16:
            if (!ffiIntegerValue(value, integer) || integer < 0 || integer > UINT16_MAX) return false;
            slot.u16 = static_cast<uint16_t>(integer); return true;
        case FfiArgKind::I32:
            if (!ffiIntegerValue(value, integer) || integer < INT32_MIN || integer > INT32_MAX) return false;
            slot.i32 = static_cast<int32_t>(integer); return true;
        case FfiArgKind::U32:
            if (!ffiIntegerValue(value, integer) || integer < 0 || static_cast<uint64_t>(integer) > UINT32_MAX) return false;
            slot.u32 = static_cast<uint32_t>(integer); return true;
        case FfiArgKind::I64:
            if (!ffiIntegerValue(value, integer)) return false;
            slot.i64 = integer; return true;
        case FfiArgKind::U64:
            if (!ffiIntegerValue(value, integer) || integer < 0) return false;
            slot.u64 = static_cast<uint64_t>(integer); return true;
        case FfiArgKind::F32:
            if (!value.isNumber()) return false;
            slot.f32 = static_cast<float>(value.isInteger() ? value.asInteger() : value.asFloat()); return true;
        case FfiArgKind::F64:
            if (!value.isNumber()) return false;
            slot.f64 = value.isInteger() ? static_cast<double>(value.asInteger()) : value.asFloat(); return true;
        case FfiArgKind::STRING:
            if (!value.isString()) return false;
            tempString = value.asString();
            slot.ptr = const_cast<char*>(tempString.c_str()); return true;
        case FfiArgKind::PTR:
            if (value.isNil()) { slot.ptr = nullptr; return true; }
            if (value.isFFIPointer()) {
                slot.ptr = reinterpret_cast<void*>(value.asFFIPointer()->address);
                return true;
            }
            if (value.isString()) {
                tempString = value.asString();
                slot.ptr = const_cast<char*>(tempString.c_str());
                return true;
            }
            if (value.isBuffer()) {
                slot.ptr = value.asBuffer().data();
                return true;
            }
            // Negative integers wrap to the matching address, the same way
            // os_pointer(), callback returns and struct fields treat them. This
            // keeps sentinels such as (void*)-1 passable.
            if (!ffiIntegerValue(value, integer)) return false;
            slot.ptr = reinterpret_cast<void*>(static_cast<uintptr_t>(integer));
            return true;
    }
    return false;
}

static void* ffiArgumentAddress(FfiArgSlot& slot, FfiArgKind kind) {
    switch (kind) {
        case FfiArgKind::I8: return &slot.i8;
        case FfiArgKind::U8: return &slot.u8;
        case FfiArgKind::I16: return &slot.i16;
        case FfiArgKind::U16: return &slot.u16;
        case FfiArgKind::I32: return &slot.i32;
        case FfiArgKind::U32: return &slot.u32;
        case FfiArgKind::I64: return &slot.i64;
        case FfiArgKind::U64: return &slot.u64;
        case FfiArgKind::F32: return &slot.f32;
        case FfiArgKind::F64: return &slot.f64;
        case FfiArgKind::PTR:
        case FfiArgKind::STRING: return &slot.ptr;
    }
    return nullptr;
}

static bool ffiPrepareArguments(RuntimeContext& interp, const std::string& functionName,
                                const std::vector<Value>& signature,
                                const std::vector<Value>& values,
                                std::vector<ffi_type*>& types,
                                std::vector<void*>& addresses,
                                std::vector<FfiArgSlot>& slots,
                                std::vector<std::string>& tempStrings) {
    if (signature.size() != values.size()) {
        interp.runtimeError(functionName + ": signature declares " + std::to_string(signature.size()) +
                            " arguments but received " + std::to_string(values.size()), 0, "");
        return false;
    }

    types.resize(signature.size());
    addresses.resize(signature.size());
    slots.resize(signature.size());
    tempStrings.resize(signature.size());
    for (size_t i = 0; i < signature.size(); ++i) {
        if (!signature[i].isString()) {
            interp.runtimeError(functionName + ": argument type at index " + std::to_string(i) +
                                " must be a string", 0, "");
            return false;
        }
        const std::string typeName = signature[i].asString();
        FfiArgKind kind;
        if (!ffiArgumentType(typeName, types[i], kind)) {
            interp.runtimeError(functionName + ": unsupported argument type '" + typeName +
                                "' at index " + std::to_string(i), 0, "");
            return false;
        }
        if (!ffiStoreArgument(values[i], kind, slots[i], tempStrings[i])) {
            interp.runtimeError(functionName + ": argument " + std::to_string(i) +
                                " is incompatible with type '" + typeName + "'", 0, "");
            return false;
        }
        addresses[i] = ffiArgumentAddress(slots[i], kind);
    }
    return true;
}

// Turn a completed FfiRet into an EZ Value according to the declared return type.
static Value ffiReadReturn(const std::string& retType, const FfiRet& r) {
    if (retType == "void")   return Value();
    // "f32" is a real 32-bit float; "float" (like "double"/"f64") is 64-bit.
    if (retType == "f32")    return Value((double)r.f);
    if (retType == "float" || retType == "double" || retType == "f64") return Value(r.d);
    if (retType == "string") {
        const char* s = reinterpret_cast<const char*>(r.i);
        return s ? Value(std::string(s)) : Value("");
    }
    // Unsigned reads: libffi already zero-extended, so the low bits are the
    // value; mask to be explicit. u64 above 2^63 cannot be represented in EZ's
    // signed 64-bit integer and comes back negative -- a documented limit.
    if (retType == "u8")  return Value((long long)(uint8_t)r.u);
    if (retType == "u16") return Value((long long)(uint16_t)r.u);
    if (retType == "u32") return Value((long long)(uint32_t)r.u);
    if (retType == "u64") return Value((long long)r.u);
    // Signed and pointer: libffi sign-extended smaller signed types already.
    return Value((long long)r.i);
}

// Marshal one EZ Value into an integer/pointer-register argument slot. Integers
// go through asInteger() -- NOT asNumber(), which is a double and silently loses
// precision above 2^53 (an int64 argument would arrive mangled). Floats still
// pass through here for os_call, which lacks per-argument typing; use os_call_sig
// for a genuine floating-point parameter.
static intptr_t ffiMarshalIntArg(const Value& v, std::string& tempStr) {
    if (v.isFFIPointer())  return static_cast<intptr_t>(v.asFFIPointer()->address);
    if (v.isInteger())      return (intptr_t)v.asInteger();
    if (v.isFloat())        return (intptr_t)v.asFloat();
    if (v.isString())     { tempStr = v.asString(); return reinterpret_cast<intptr_t>(tempStr.c_str()); }
    if (v.isBuffer())       return reinterpret_cast<intptr_t>(v.asBuffer().data());
    if (v.isBool())         return v.asBool() ? 1 : 0;
    return 0;
}

// ── Cross-platform crash-guarded FFI call ───────────────────────────────────
// Wraps ffi_call with a platform-specific crash guard so that an access
// violation or segfault inside the native function surfaces as a catchable
// EZ runtime error rather than killing the interpreter process.
static bool ffi_call_helper(void* funcPtr, size_t argc, ffi_type** argTypes, void** argValues, ffi_type* retType, void* retBuffer, RuntimeContext& interp) {
    ffi_cif cif;
    if (ffi_prep_cif(&cif, FFI_DEFAULT_ABI, (unsigned int)argc, retType, argTypes) == FFI_OK) {
        bool crashed = false;

#ifdef _WIN32
#ifdef _MSC_VER
        __try {
            ffi_call(&cif, reinterpret_cast<void(*)()>(funcPtr), retBuffer, argValues);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            crashed = true;
        }
#else
        PVOID vehHandler = AddVectoredExceptionHandler(1, FfiVectoredHandler);
        if (setjmp(os_call_jmp_env) == 0) {
            ffi_call(&cif, reinterpret_cast<void(*)()>(funcPtr), retBuffer, argValues);
        } else {
            crashed = true;
        }
        RemoveVectoredExceptionHandler(vehHandler);
#endif
#else
        // POSIX: use sigsetjmp/siglongjmp via the same guard as SAFE_MEMORY_OP.
        posix_ffi_guard_active = 1;
        if (sigsetjmp(posix_ffi_jmp_env, 1) == 0) {
            ffi_call(&cif, reinterpret_cast<void(*)()>(funcPtr), retBuffer, argValues);
        } else {
            crashed = true;
        }
        posix_ffi_guard_active = 0;
#endif

        if (crashed) {
            interp.runtimeError("os_call: Access violation or fatal memory fault inside native library.", 0, "");
            return false;
        }
        return true;
    }
    interp.runtimeError("os_call: Failed to prepare FFI CIF", 0, "");
    return false;
}

void registerFFICall(RuntimeContext& interp) {
    // ── os_load_lib ─────────────────────────────────────────────────────────
    // Load a shared library by name. Returns the handle as an integer.
    // Windows: LoadLibraryA  |  POSIX: dlopen
    interp.defineGlobal("os_load_lib", Value::makeNativeFunction("os_load_lib", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!args[0].isString()) return Value();
            std::string libName = args[0].asString();
            if (!SecurityPolicy::checkFFI(interp, libName)) return Value();
            // --dll-path / EZ_DLL_PATH / bundled (--static) / script and exe
            // directories, then the OS loader. See utils/DllResolver.h.
            std::string target = DllResolver::resolve(libName);
#ifdef _WIN32
            // A resolved file path loads with its own directory on the search
            // path, so a DLL that depends on a sibling DLL finds it there.
            // (LOAD_WITH_ALTERED_SEARCH_PATH is only valid for absolute paths.)
            DWORD flags = std::filesystem::path(target).is_absolute()
                              ? LOAD_WITH_ALTERED_SEARCH_PATH : 0;
            HMODULE handle = LoadLibraryExA(target.c_str(), NULL, flags);
            if (handle) ffiTrackLibrary(reinterpret_cast<uintptr_t>(handle));
            return Value((long long)(reinterpret_cast<uintptr_t>(handle)));
#else
            void* handle = dlopen(target.c_str(), RTLD_LAZY);
            if (handle) ffiTrackLibrary(reinterpret_cast<uintptr_t>(handle));
            return Value((long long)(reinterpret_cast<uintptr_t>(handle)));
#endif
        }));


        interp.defineGlobal("os_free_lib", Value::makeNativeFunction("os_free_lib", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!ffiIsPointerValue(args[0])) {
                interp.runtimeError("os_free_lib expects a pointer or numeric library handle", 0, "");
                return Value();
            }
            uintptr_t address = ffiPointerAddress(args[0]);
            if (!ffiBeginLibraryRelease(address)) {
                interp.runtimeError("os_free_lib: handle was not returned by os_load_lib or is already being released", 0, "");
                return Value();
            }
            bool released = false;
            std::string releaseError;
#ifdef _WIN32
            HMODULE handle = reinterpret_cast<HMODULE>(address);
            released = FreeLibrary(handle) != 0;
            if (!released) {
                releaseError = "Windows error " + std::to_string(GetLastError());
            }
#else
            void* handle = reinterpret_cast<void*>(address);
            released = dlclose(handle) == 0;
            if (!released) {
                const char* error = dlerror();
                releaseError = error ? error : "unknown dynamic-loader error";
            }
#endif
            ffiFinishLibraryRelease(address, released);
            if (!released) {
                interp.runtimeError("os_free_lib: failed to release library handle: " + releaseError, 0, "");
            }
            return Value();
        }));


    // ── os_get_func ─────────────────────────────────────────────────────────
    // Look up a function symbol in a loaded library. Returns the pointer as an integer.
    // Windows: GetProcAddress  |  POSIX: dlsym
    interp.defineGlobal("os_get_func", Value::makeNativeFunction("os_get_func", 2,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!ffiIsPointerValue(args[0]) || !args[1].isString()) return Value();
#ifdef _WIN32
            HMODULE handle = reinterpret_cast<HMODULE>(ffiPointerAddress(args[0]));
            FARPROC proc = GetProcAddress(handle, args[1].asString().c_str());
            return Value((long long)(reinterpret_cast<uintptr_t>(proc)));
#else
            void* handle = reinterpret_cast<void*>(ffiPointerAddress(args[0]));
            void* proc = dlsym(handle, args[1].asString().c_str());
            return Value((long long)(reinterpret_cast<uintptr_t>(proc)));
#endif
        }));


    // ── os_call ─────────────────────────────────────────────────────────────
    // Call a native function pointer. All arguments are passed as integer/pointer
    // register slots (no floating-point); use os_call_sig for float parameters.
    interp.defineGlobal("os_call", Value::makeNativeFunction("os_call", -1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (args.size() < 2 || !ffiIsPointerValue(args[0]) || !args[1].isString()) return Value();
            void* funcPtr = reinterpret_cast<void*>(ffiPointerAddress(args[0]));
            if (!funcPtr) {
                interp.runtimeError("os_call: Null function pointer or function not found.", 0, "");
                return Value();
            }
            
            size_t argc = args.size() - 2;
            std::string retType = args[1].asString();
            
            // Every argument occupies one integer/pointer register slot. os_call
            // has no per-argument typing, so a real floating-point parameter must
            // go through os_call_sig; here integers are marshalled EXACTLY (via
            // asInteger(), not a lossy double).
            std::vector<ffi_type*> argTypes(argc, &ffi_type_pointer);
            std::vector<void*> argValues(argc);
            std::vector<intptr_t> cArgs(argc, 0);
            std::vector<std::string> tempStrings(argc);

            for (size_t i = 0; i < argc; i++) {
                cArgs[i] = ffiMarshalIntArg(args[i + 2], tempStrings[i]);
                argValues[i] = &cArgs[i];
            }

            ffi_type* rType = nullptr;
            if (!ffiReturnType(retType, rType)) {
                interp.runtimeError("os_call: unsupported return type '" + retType + "'", 0, "");
                return Value();
            }
            FfiRet retBuffer; retBuffer.i = 0;

            if (!ffi_call_helper(funcPtr, argc, argTypes.data(), argValues.data(), rType, &retBuffer, interp)) {
                return Value();
            }
            return ffiReadReturn(retType, retBuffer);
        }));


    // ── os_call_sig ─────────────────────────────────────────────────────────
    // Call a native function with per-argument type specification, allowing
    // proper floating-point register passing.
    interp.defineGlobal("os_call_sig", Value::makeNativeFunction("os_call_sig", -1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (args.size() < 3 || !ffiIsPointerValue(args[0]) || !args[1].isString() || !args[2].isArray()) {
                interp.runtimeError("os_call_sig expects (ptr, returnType, signatureArray, ...args)", 0, "");
                return Value();
            }
            void* funcPtr = reinterpret_cast<void*>(ffiPointerAddress(args[0]));
            if (!funcPtr) {
                interp.runtimeError("os_call_sig: Null function pointer.", 0, "");
                return Value();
            }
            
            std::string retType = args[1].asString();
            auto sigArray = args[2].asArray().getElementsCopy();
            std::vector<Value> values(args.begin() + 3, args.end());
            std::vector<ffi_type*> argTypes;
            std::vector<void*> argValues;
            std::vector<FfiArgSlot> slots;
            std::vector<std::string> tempStrings;
            if (!ffiPrepareArguments(interp, "os_call_sig", sigArray, values,
                                     argTypes, argValues, slots, tempStrings))
                return Value();

            ffi_type* rType = nullptr;
            if (!ffiReturnType(retType, rType)) {
                interp.runtimeError("os_call_sig: unsupported return type '" + retType + "'", 0, "");
                return Value();
            }
            FfiRet retBuffer; retBuffer.i = 0;

            if (!ffi_call_helper(funcPtr, argTypes.size(), argTypes.data(), argValues.data(), rType, &retBuffer, interp)) {
                return Value();
            }
            return ffiReadReturn(retType, retBuffer);
        }));


    // ── os_call_sig_arr ─────────────────────────────────────────────────────
    // Same as os_call_sig but with arguments passed as an array, lifting the
    // fixed argument-count ceiling.
    interp.defineGlobal("os_call_sig_arr", Value::makeNativeFunction("os_call_sig_arr", 4,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!ffiIsPointerValue(args[0]) || !args[1].isString() || !args[2].isArray() || !args[3].isArray()) {
                interp.runtimeError("os_call_sig_arr expects (ptr, retType, sigArray, argsArray)", 0, "");
                return Value();
            }
            void* funcPtr = reinterpret_cast<void*>(ffiPointerAddress(args[0]));
            if (!funcPtr) { interp.runtimeError("os_call_sig_arr: null function pointer", 0, ""); return Value(); }

            std::string retType  = args[1].asString();
            auto sigArray        = args[2].asArray().getElementsCopy();
            auto userArgs        = args[3].asArray().getElementsCopy();
            std::vector<ffi_type*> argTypes;
            std::vector<void*> argValues;
            std::vector<FfiArgSlot> slots;
            std::vector<std::string> tempStrings;
            if (!ffiPrepareArguments(interp, "os_call_sig_arr", sigArray, userArgs,
                                     argTypes, argValues, slots, tempStrings))
                return Value();

            ffi_type* rType = nullptr;
            if (!ffiReturnType(retType, rType)) {
                interp.runtimeError("os_call_sig_arr: unsupported return type '" + retType + "'", 0, "");
                return Value();
            }
            FfiRet retBuffer; retBuffer.i = 0;
            if (!ffi_call_helper(funcPtr, argTypes.size(), argTypes.data(), argValues.data(), rType, &retBuffer, interp))
                return Value();
            return ffiReadReturn(retType, retBuffer);
        }));
}
