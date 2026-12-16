#ifndef EZ_BUILTINS_FFI_INTERNAL_H
#define EZ_BUILTINS_FFI_INTERNAL_H

// ============================================================================
// Shared plumbing for the FFI builtins.
//
// The FFI layer used to be one 1200-line translation unit. It is split by
// concern now -- memory, calling, callbacks, structs -- and this header holds
// only what more than one of those files needs. Anything used by a single file
// stays `static` inside it.
//
// Layout:
//   FFI.cpp           registerFFIBuiltins() -- calls the four group registrars
//   FFI_Support.cpp   allocation registry, bounds checking, the SEH guard
//   FFI_Memory.cpp    os_alloc/os_free and every os_read_*/os_write_*
//   FFI_Call.cpp      os_load_lib/os_get_func/os_call/os_call_sig[_arr]
//   FFI_Callback.cpp  os_ffi_create_callback/free/is_callback, proxy WndProc
//   FFI_Struct.cpp    os_struct_alloc/pack/unpack
// ============================================================================

#include "runtime/objects/EZObjects.h"
#include "runtime/RuntimeContext.h"
#include "vm/BytecodeVM.h"
#include "builtins/Builtins.h"
#include "eventloop/EventLoop.h"

#include <ffi.h>
#include <unordered_map>
#include <map>
#include <mutex>
#include <thread>
#include <future>
#include <cstdint>
#include <iostream>
#include <chrono>
#include <cmath>
#include <limits>
#include <vector>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX 1
#endif
#define NOCOMM
#include <windows.h>
#include <setjmp.h>
#include <conio.h>
#include <shellapi.h>
#else
// POSIX: dynamic library loading and crash-guarded FFI
#include <dlfcn.h>
#include <signal.h>
#include <setjmp.h>
#endif

// EZFuture is Windows-native and must come after windows.h.
#include "runtime/EZFuture.h"

// ── Allocation registry ─────────────────────────────────────────────────────
// os_alloc blocks are tracked so os_read_*/os_write_* can reject an access that
// starts inside a managed block and runs past its end. Raw pointers handed back
// by native code are untracked and therefore unchecked -- see ffiBoundsCheck.
void ffiTrackAlloc(uintptr_t addr, size_t size);
bool ffiUntrackAlloc(uintptr_t addr);
void ffiGetAllocationStats(size_t& allocationCount, size_t& allocatedBytes);
void ffiTrackLibrary(uintptr_t handle);
bool ffiBeginLibraryRelease(uintptr_t handle);
void ffiFinishLibraryRelease(uintptr_t handle, bool released);
void ffiGetLibraryStats(size_t& libraryCount, size_t& referenceCount);
void ffiGetCallbackStats(size_t& callbackCount, size_t& activeCallCount);
bool ffiBoundsCheck(RuntimeContext& interp, uintptr_t base, size_t offset, size_t accessSize);

inline bool ffiIsPointerValue(const Value& value) {
    if (value.isFFIPointer() || value.isInteger()) return true;
    if (!value.isFloat()) return false;
    const double address = value.asFloatUnsafe();
    const double addressLimit = std::ldexp(1.0, std::numeric_limits<uintptr_t>::digits);
    return std::isfinite(address) && address >= 0 && address < addressLimit;
}

inline uintptr_t ffiPointerAddress(const Value& value) {
    if (value.isFFIPointer()) return value.asFFIPointer()->address;
    if (value.isInteger()) return static_cast<uintptr_t>(value.asIntegerUnsafe());
    if (!value.isFloat()) return 0;
    const double address = value.asFloatUnsafe();
    const double addressLimit = std::ldexp(1.0, std::numeric_limits<uintptr_t>::digits);
    if (!std::isfinite(address) || address < 0 || address >= addressLimit) {
        return 0;
    }
    return static_cast<uintptr_t>(address);
}

// Shrink a requested length to what is actually left in the tracked block that
// `addr` falls inside; returns `requested` unchanged for an untracked pointer.
//
// This is for reads whose length argument is a CAP rather than a promise --
// os_read_string_ptr_n(ptr, 65536) means "stop at the NUL, and never scan past
// 65536 bytes", not "65536 bytes are readable". Rejecting such a call because
// the allocation is smaller than the cap would break every sensible use; the
// right answer is to lower the cap to the end of the block.
size_t ffiClampToBlock(uintptr_t addr, size_t requested);
inline bool ffiValidateOffset(RuntimeContext& interp, const Value& value, size_t& offset) {
    if (!value.isNumber()) {
        interp.runtimeError("FFI memory offset must be a finite non-negative integer", 0, "");
        return false;
    }
    if (value.isInteger()) {
        long long raw = value.asIntegerUnsafe();
        if (raw < 0 || static_cast<uint64_t>(raw) > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
            interp.runtimeError("FFI memory offset out of range", 0, "");
            return false;
        }
        offset = static_cast<size_t>(raw);
        return true;
    }
    inline size_t ffiSafeOffsetValue(const Value& value) {
        size_t offset = 0;
        if (value.isInteger()) {
            long long raw = value.asIntegerUnsafe();
            if (raw >= 0 && static_cast<uint64_t>(raw) <= static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
                offset = static_cast<size_t>(raw);
            }
        } else if (value.isFloat()) {
            double raw = value.asFloatUnsafe();
            if (std::isfinite(raw) && raw >= 0.0 && std::floor(raw) == raw &&
                raw <= static_cast<double>(std::numeric_limits<size_t>::max())) {
                offset = static_cast<size_t>(raw);
            }
        }
        return offset;
    }
    double raw = value.asFloatUnsafe();
    if (!std::isfinite(raw) || raw < 0.0 || std::floor(raw) != raw ||
        raw > static_cast<double>(std::numeric_limits<size_t>::max())) {
        interp.runtimeError("FFI memory offset must be a finite non-negative integer", 0, "");
        return false;
    }
    offset = static_cast<size_t>(raw);
    return true;
}

// ── Crash guard ─────────────────────────────────────────────────────────────
// A bad native call or pointer dereference must surface as a catchable EZ error
// rather than killing the process. MSVC uses __try/__except directly; MinGW has
// no SEH, so a vectored handler longjmps back out. POSIX uses sigaction for
// SIGSEGV/SIGBUS with sigsetjmp/siglongjmp.
#ifdef _WIN32
#ifndef _MSC_VER
extern thread_local jmp_buf os_call_jmp_env;  // thread_local: safe under concurrent spawn()
LONG CALLBACK FfiVectoredHandler(PEXCEPTION_POINTERS ExceptionInfo);
#endif
#else
// POSIX crash guard state -- thread_local so concurrent spawn() FFI calls
// each have their own recovery point.
extern thread_local sigjmp_buf posix_ffi_jmp_env;
extern thread_local volatile sig_atomic_t posix_ffi_guard_active;
void posixFfiInstallHandlers();
#endif

// One-line guard for the read/write builtins. `retExpr` is what to return on a
// rejected access (nil for writes, a zero Value for reads).
#define FFI_BOUNDS(interp, args, accessSize, retExpr) \
    do { \
        size_t __ffiOffset = 0; \
        if (!ffiValidateOffset((interp), (args)[1], __ffiOffset)) return retExpr; \
        if (!ffiBoundsCheck((interp), ffiPointerAddress((args)[0]), __ffiOffset, (accessSize))) return retExpr; \
    } while(0)

#ifdef _WIN32
#ifdef _MSC_VER
#define SAFE_MEMORY_OP(interp, op) \
    do { \
        bool __crashed = false; \
        __try { op; } \
        __except (EXCEPTION_EXECUTE_HANDLER) { __crashed = true; } \
        if (__crashed) { interp.runtimeError("FFI memory access violation", 0, ""); return Value(); } \
    } while(0)
#else
#define SAFE_MEMORY_OP(interp, op) \
    do { \
        bool __crashed = false; \
        PVOID __vehHandler = AddVectoredExceptionHandler(1, FfiVectoredHandler); \
        if (setjmp(os_call_jmp_env) == 0) { \
            op; \
        } else { \
            __crashed = true; \
        } \
        RemoveVectoredExceptionHandler(__vehHandler); \
        if (__crashed) { interp.runtimeError("FFI memory access violation", 0, ""); return Value(); } \
    } while(0)
#endif
#else
// POSIX: use sigsetjmp/siglongjmp to recover from SIGSEGV/SIGBUS inside FFI
// memory operations. The signal handler checks posix_ffi_guard_active so it
// only longjmps when we are inside a guarded region; stray signals outside
// FFI code re-raise with the default handler.
#define SAFE_MEMORY_OP(interp, op) \
    do { \
        bool __crashed = false; \
        posix_ffi_guard_active = 1; \
        if (sigsetjmp(posix_ffi_jmp_env, 1) == 0) { \
            op; \
        } else { \
            __crashed = true; \
        } \
        posix_ffi_guard_active = 0; \
        if (__crashed) { interp.runtimeError("FFI memory access violation", 0, ""); return Value(); } \
    } while(0)
#endif

// ── Group registrars ────────────────────────────────────────────────────────
// Called in order by registerFFIBuiltins(). The order is not significant --
// every name lands in the same global namespace -- but it is kept the same as
// the original single-file version so `ez --dump`-style listings do not shuffle.
void registerFFIMemory(RuntimeContext& interp);
void registerFFICall(RuntimeContext& interp);
void registerFFIStruct(RuntimeContext& interp);
void registerFFICallback(RuntimeContext& interp);
void registerFFINamespaces(RuntimeContext& interp);

#endif // EZ_BUILTINS_FFI_INTERNAL_H
