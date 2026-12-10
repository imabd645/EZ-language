#include "FFIInternal.h"
#include "gc/CycleCollector.h"
#include "builtins/Deprecation.h"
#include <atomic>
#include <memory>
#include <string>

namespace {
struct NamespaceEntry {
    const char* legacyName;
    const char* namespaceName;
    const char* memberName;
};

constexpr NamespaceEntry entries[] = {
    {"os_pointer", "Memory", "pointer"},
    {"os_pointer_address", "Memory", "pointerAddress"},
    {"os_pointer_add", "Memory", "pointerAdd"},
    {"os_alloc", "Memory", "alloc"},
    {"os_free", "Memory", "free"},
    {"os_read_uint64", "Memory", "readUInt64"},
    {"os_read_int64", "Memory", "readInt64"},
    {"os_write_uint64", "Memory", "writeUInt64"},
    {"os_write_int64", "Memory", "writeInt64"},
    {"os_read_uint32", "Memory", "readUInt32"},
    {"os_read_int32", "Memory", "readInt32"},
    {"os_write_uint32", "Memory", "writeUInt32"},
    {"os_write_int32", "Memory", "writeInt32"},
    {"os_read_uint16", "Memory", "readUInt16"},
    {"os_read_int16", "Memory", "readInt16"},
    {"os_write_uint16", "Memory", "writeUInt16"},
    {"os_write_int16", "Memory", "writeInt16"},
    {"os_read_float32", "Memory", "readFloat32"},
    {"os_write_float32", "Memory", "writeFloat32"},
    {"os_read_float64", "Memory", "readFloat64"},
    {"os_write_float64", "Memory", "writeFloat64"},
    {"os_read_float", "Memory", "readFloat"},
    {"os_write_float", "Memory", "writeFloat"},
    {"os_read_double", "Memory", "readDouble"},
    {"os_write_double", "Memory", "writeDouble"},
    {"os_read_byte", "Memory", "readByte"},
    {"os_write_byte", "Memory", "writeByte"},
    {"os_read_string_ptr", "Memory", "readString"},
    {"os_read_string_ptr_n", "Memory", "readStringN"},
    {"os_write_string", "Memory", "writeString"},
    {"os_load_lib", "Library", "load"},
    {"os_free_lib", "Library", "free"},
    {"os_get_func", "Library", "getFunction"},
    {"os_call", "Call", "call"},
    {"os_call_sig", "Call", "callTyped"},
    {"os_call_sig_arr", "Call", "callTypedArray"},
    {"os_struct_alloc", "Struct", "alloc"},
    {"os_struct_pack", "Struct", "pack"},
    {"os_struct_unpack", "Struct", "unpack"},
    {"os_get_proxy_wndproc", "Callback", "proxyWndProc"},
    {"os_ffi_create_callback", "Callback", "create"},
    {"os_ffi_free_callback", "Callback", "free"},
    {"os_is_callback", "Callback", "isCallback"},
    {"os_ffi_resource_stats", "Diagnostics", "resourceStats"},
};

Value makeForwarder(const std::string& exposedName, const Value& implementation) {
    // Reuse the implementation's callable under the new name instead of routing
    // every call through RuntimeContext::callFunction(): memory accessors sit in
    // tight loops, and the extra dispatch layer made them noticeably slower.
    const auto& native = *implementation.asNativeFunction();
    return Value::makeNativeFunction(exposedName, native.arity, native.function);
}

Value makeDeprecatedAlias(const std::string& oldName, const std::string& newName,
                          const Value& implementation) {
    const auto& native = *implementation.asNativeFunction();
    NativeFn target = native.function;
    // The warning is once per process, so skip the keyed lookup after the first call.
    auto warned = std::make_shared<std::atomic<bool>>(false);
    return Value::makeNativeFunction(oldName, native.arity,
        [oldName, newName, target, warned](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!warned->exchange(true, std::memory_order_relaxed)) {
                emitWarningOnce("deprecated-builtin:" + oldName,
                                "'" + oldName + "' is deprecated; use '" + newName +
                                "' instead. The top-level alias will be removed in a future release.");
            }
            return target(interp, args);
        });
}

std::shared_ptr<EZClass> makeNamespace(const std::string& name) {
    auto result = std::make_shared<EZClass>(name);
    CycleCollector::instance().track(result, ValueType::CLASS);
    return result;
}

void registerLegacyAlias(RuntimeContext& interp, const char* legacyName,
                         const std::string& newName, const std::shared_ptr<EZClass>& group) {
    Value implementation;
    auto globals = interp.getGlobalEnv();
    if (!globals || !globals->getIfExists(legacyName, implementation) ||
        !implementation.isNativeFunction()) {
        return;
    }
    group->setStaticMember(newName.substr(newName.find_last_of('.') + 1),
                           makeForwarder(newName, implementation));
    interp.defineGlobal(legacyName, makeDeprecatedAlias(legacyName, newName, implementation));
}
}

void registerFFINamespaces(RuntimeContext& interp) {
    auto ffi = makeNamespace("FFI");
    auto memory = makeNamespace("FFI.Memory");
    auto library = makeNamespace("FFI.Library");
    auto call = makeNamespace("FFI.Call");
    auto structure = makeNamespace("FFI.Struct");
    auto callback = makeNamespace("FFI.Callback");
    auto diagnostics = makeNamespace("FFI.Diagnostics");

    ffi->setStaticMember("Memory", Value(memory));
    ffi->setStaticMember("Library", Value(library));
    ffi->setStaticMember("Call", Value(call));
    ffi->setStaticMember("Struct", Value(structure));
    ffi->setStaticMember("Callback", Value(callback));
    ffi->setStaticMember("Diagnostics", Value(diagnostics));

    for (const auto& entry : entries) {
        std::shared_ptr<EZClass> group;
        if (std::string(entry.namespaceName) == "Memory") group = memory;
        else if (std::string(entry.namespaceName) == "Library") group = library;
        else if (std::string(entry.namespaceName) == "Call") group = call;
        else if (std::string(entry.namespaceName) == "Struct") group = structure;
        else if (std::string(entry.namespaceName) == "Callback") group = callback;
        else group = diagnostics;
        const std::string newName = "FFI." + std::string(entry.namespaceName) + "." + entry.memberName;
        registerLegacyAlias(interp, entry.legacyName, newName, group);
    }

    interp.defineGlobal("FFI", Value(ffi));

    auto bufferNamespace = makeNamespace("Buffer");
    registerLegacyAlias(interp, "os_buffer_from_ptr", "Buffer.fromPointer", bufferNamespace);
    registerLegacyAlias(interp, "os_buffer_addr", "Buffer.address", bufferNamespace);
    interp.defineGlobal("Buffer", Value(bufferNamespace));
}
