#include "FFIInternal.h"

// ============================================================================
// FFI entry point. Keeps the name and signature declared in Builtins.h so
// Builtins.cpp is unchanged; the FFI groups and resource snapshot are registered here.
// ============================================================================

void registerFFIBuiltins(RuntimeContext& interp) {
#ifndef _WIN32
    static bool handlersInstalled = false;
    if (!handlersInstalled) {
        posixFfiInstallHandlers();
        handlersInstalled = true;
    }
#endif
    registerFFIMemory(interp);
    registerFFICall(interp);
    registerFFIStruct(interp);
    registerFFICallback(interp);

    interp.defineGlobal("os_ffi_resource_stats", Value::makeNativeFunction("os_ffi_resource_stats", 0,
        [](RuntimeContext&, const std::vector<Value>&) -> Value {
            size_t allocationCount, allocatedBytes;
            size_t libraryCount, libraryReferences;
            size_t callbackCount, activeCallCount;
            ffiGetAllocationStats(allocationCount, allocatedBytes);
            ffiGetLibraryStats(libraryCount, libraryReferences);
            ffiGetCallbackStats(callbackCount, activeCallCount);

            const auto asInteger = [](size_t value) {
                const size_t maxInteger = static_cast<size_t>(std::numeric_limits<long long>::max());
                return Value(static_cast<long long>(value > maxInteger ? maxInteger : value));
            };
            Value stats = Value::makeDictionary();
            stats.asDictionary().set("allocations", asInteger(allocationCount));
            stats.asDictionary().set("allocated_bytes", asInteger(allocatedBytes));
            stats.asDictionary().set("libraries", asInteger(libraryCount));
            stats.asDictionary().set("library_references", asInteger(libraryReferences));
            stats.asDictionary().set("callbacks", asInteger(callbackCount));
            stats.asDictionary().set("active_callbacks", asInteger(activeCallCount));
            return stats;
        }));

    registerFFINamespaces(interp);
}
