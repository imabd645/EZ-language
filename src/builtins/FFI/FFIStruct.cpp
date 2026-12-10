#include "FFIInternal.h"
#include <cstring>
#include <cmath>
#include <limits>

// ============================================================================
// Struct layout: size/alignment computation, packing EZ values into a buffer
// and unpacking them back out, following C struct padding rules.
// ============================================================================

struct StructField {
    size_t size;
    size_t align;
    size_t offset;
    std::string type;
};

struct StructLayout {
    std::vector<StructField> fields;
    size_t totalSize;
    size_t maxAlign;
};

template<typename T>
static T readStructValue(const uint8_t* source) {
    T value{};
    std::memcpy(&value, source, sizeof(value));
    return value;
}

template<typename T>
static void writeStructValue(uint8_t* destination, T value) {
    std::memcpy(destination, &value, sizeof(value));
}

static bool alignStructOffset(size_t offset, size_t alignment, size_t& aligned) {
    const size_t remainder = offset % alignment;
    const size_t padding = remainder == 0 ? 0 : alignment - remainder;
    if (offset > std::numeric_limits<size_t>::max() - padding) return false;
    aligned = offset + padding;
    return true;
}

// Integer fields accept anything that fits the field's width as either signed or
// unsigned (so -1 and 0xFFFFFFFF both fit "u32"), but not values that fit
// neither, which used to wrap silently.
static bool structIntegerFits(const Value& val, int64_t lo, uint64_t hi) {
    if (!val.isNumber()) return true; // non-numbers keep the legacy "write 0"
    int64_t v;
    if (val.isInteger()) {
        v = val.asInteger();
    } else {
        const double d = val.asFloat();
        if (!std::isfinite(d) || std::trunc(d) != d ||
            d < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
            d >= -static_cast<double>(std::numeric_limits<int64_t>::min())) return false;
        v = static_cast<int64_t>(d);
    }
    if (v < 0) return v >= lo;
    return static_cast<uint64_t>(v) <= hi;
}

static bool parseStructType(const std::string& type, size_t& size, size_t& align) {
    if (type == "i8") { size = sizeof(int8_t); align = alignof(int8_t); return true; }
    if (type == "u8") { size = sizeof(uint8_t); align = alignof(uint8_t); return true; }
    if (type == "i16") { size = sizeof(int16_t); align = alignof(int16_t); return true; }
    if (type == "u16") { size = sizeof(uint16_t); align = alignof(uint16_t); return true; }
    if (type == "i32") { size = sizeof(int32_t); align = alignof(int32_t); return true; }
    if (type == "u32") { size = sizeof(uint32_t); align = alignof(uint32_t); return true; }
    if (type == "f32") { size = sizeof(float); align = alignof(float); return true; }
    if (type == "i64") { size = sizeof(int64_t); align = alignof(int64_t); return true; }
    if (type == "u64") { size = sizeof(uint64_t); align = alignof(uint64_t); return true; }
    if (type == "f64") { size = sizeof(double); align = alignof(double); return true; }
    if (type == "ptr") { size = sizeof(void*); align = alignof(void*); return true; }
    return false;
}

static StructLayout computeStructLayout(RuntimeContext& interp, const char* fnName,
                                        const std::vector<Value>& layoutArray, bool& ok) {
    StructLayout layout;
    layout.totalSize = 0;
    layout.maxAlign = 1;
    ok = true;

    for (const auto& val : layoutArray) {
        if (!val.isString()) {
            interp.runtimeError(std::string(fnName) + ": layout elements must be type name strings", 0, "");
            ok = false;
            return layout;
        }
        std::string type = val.asString();
        size_t size = 0, align = 0;
        if (!parseStructType(type, size, align)) {
            interp.runtimeError(std::string(fnName) + ": invalid struct field type '" + type +
                                "' (valid: i8, u8, i16, u16, i32, u32, f32, i64, u64, f64, ptr)", 0, "");
            ok = false;
            return layout;
        }

        if (align > layout.maxAlign) layout.maxAlign = align;
        
        size_t fieldOffset;
        if (!alignStructOffset(layout.totalSize, align, fieldOffset) ||
            fieldOffset > std::numeric_limits<size_t>::max() - size) {
            interp.runtimeError(std::string(fnName) + ": struct layout size overflow", 0, "");
            ok = false;
            return layout;
        }
        
        StructField field;
        field.size = size;
        field.align = align;
        field.offset = fieldOffset;
        field.type = type;
        layout.fields.push_back(field);
        
        layout.totalSize = fieldOffset + size;
    }

    if (!alignStructOffset(layout.totalSize, layout.maxAlign, layout.totalSize)) {
        interp.runtimeError(std::string(fnName) + ": struct layout size overflow", 0, "");
        ok = false;
    }
    return layout;
}



void registerFFIStruct(RuntimeContext& interp) {
    interp.defineGlobal("os_struct_alloc", Value::makeNativeFunction("os_struct_alloc", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!args[0].isArray()) {
                interp.runtimeError("os_struct_alloc expects an array of strings", 0, "");
                return Value();
            }
            auto layoutArray = args[0].asArray().getElementsCopy();
            bool ok = false;
            StructLayout layout = computeStructLayout(interp, "os_struct_alloc", layoutArray, ok);
            if (!ok) return Value();
            return Value(std::make_shared<EZBuffer>(layout.totalSize));
        }));


    interp.defineGlobal("os_struct_pack", Value::makeNativeFunction("os_struct_pack", -1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (args.size() < 2 || !args[0].isArray() || !args[1].isArray()) {
                interp.runtimeError("os_struct_pack expects (layout_array, values_array, [buffer])", 0, "");
                return Value();
            }
            auto layoutArray = args[0].asArray().getElementsCopy();
            auto valuesArray = args[1].asArray().getElementsCopy();
            bool ok = false;
            StructLayout layout = computeStructLayout(interp, "os_struct_pack", layoutArray, ok);
            if (!ok) return Value();
            
            Value bufVal;
            if (args.size() >= 3 && args[2].isBuffer()) {
                bufVal = args[2];
                if (bufVal.asBuffer().size() < layout.totalSize) {
                    interp.runtimeError("os_struct_pack: buffer too small", 0, "");
                    return Value();
                }
            } else {
                bufVal = Value(std::make_shared<EZBuffer>(layout.totalSize));
            }
            
            uint8_t* base = bufVal.asBuffer().data();
            for (size_t i = 0; i < layout.fields.size() && i < valuesArray.size(); i++) {
                const auto& field = layout.fields[i];
                Value val = valuesArray[i];
                uint8_t* ptr = base + field.offset;

                {
                    int64_t lo = 0; uint64_t hi = 0; bool checked = true;
                    if (field.type == "i8" || field.type == "u8")        { lo = INT8_MIN;  hi = UINT8_MAX; }
                    else if (field.type == "i16" || field.type == "u16") { lo = INT16_MIN; hi = UINT16_MAX; }
                    else if (field.type == "i32" || field.type == "u32") { lo = INT32_MIN; hi = UINT32_MAX; }
                    else checked = false;
                    if (checked && !structIntegerFits(val, lo, hi)) {
                        interp.runtimeError("os_struct_pack: value " + val.toString() + " for field " +
                                            std::to_string(i) + " does not fit in '" + field.type + "'", 0, "");
                        return Value();
                    }
                }
                
                if (field.type == "i8" || field.type == "u8") {
                    writeStructValue(ptr, static_cast<uint8_t>(val.isNumber() ? val.asNumber() : 0));
                } else if (field.type == "i16" || field.type == "u16") {
                    writeStructValue(ptr, static_cast<uint16_t>(val.isNumber() ? val.asNumber() : 0));
                } else if (field.type == "i32" || field.type == "u32") {
                    writeStructValue(ptr, static_cast<uint32_t>(val.isNumber() ? val.asNumber() : 0));
                } else if (field.type == "i64") {
                    const int64_t value = val.isInteger()
                        ? static_cast<int64_t>(val.asInteger())
                        : static_cast<int64_t>(val.isNumber() ? val.asFloat() : 0);
                    writeStructValue(ptr, value);
                } else if (field.type == "u64") {
                    const uint64_t value = val.isInteger()
                        ? static_cast<uint64_t>(val.asInteger())
                        : static_cast<uint64_t>(val.isNumber() ? val.asFloat() : 0);
                    writeStructValue(ptr, value);
                } else if (field.type == "ptr") {
                    uintptr_t address = 0;
                    if (val.isFFIPointer()) {
                        address = val.asFFIPointer()->address;
                    } else if (val.isInteger()) {
                        address = static_cast<uintptr_t>(val.asInteger());
                    } else if (val.isFloat()) {
                        address = static_cast<uintptr_t>(val.asFloat());
                    }
                    writeStructValue(ptr, address);
                } else if (field.type == "f32") {
                    writeStructValue(ptr, static_cast<float>(val.isNumber() ? val.asFloat() : 0.0f));
                } else if (field.type == "f64") {
                    writeStructValue(ptr, val.isNumber() ? val.asFloat() : 0.0);
                }
            }
            
            return bufVal;
        }));


    interp.defineGlobal("os_struct_unpack", Value::makeNativeFunction("os_struct_unpack", 2,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!args[0].isArray()) {
                interp.runtimeError("os_struct_unpack expects (layout_array, buffer_or_ptr)", 0, "");
                return Value();
            }
            auto layoutArray = args[0].asArray().getElementsCopy();
            bool ok = false;
            StructLayout layout = computeStructLayout(interp, "os_struct_unpack", layoutArray, ok);
            if (!ok) return Value();
            
            uint8_t* base = nullptr;
            if (args[1].isBuffer()) {
                if (args[1].asBuffer().size() < layout.totalSize) {
                    interp.runtimeError("os_struct_unpack: buffer too small", 0, "");
                    return Value();
                }
                base = args[1].asBuffer().data();
            } else if (ffiIsPointerValue(args[1])) {
                base = reinterpret_cast<uint8_t*>(ffiPointerAddress(args[1]));
            } else {
                interp.runtimeError("os_struct_unpack: expects buffer or pointer address", 0, "");
                return Value();
            }
            
            if (!base) return Value::makeArray({});

            std::vector<Value> results;
            SAFE_MEMORY_OP(interp, {
            for (size_t i = 0; i < layout.fields.size(); i++) {
                const auto& field = layout.fields[i];
                uint8_t* ptr = base + field.offset;
                
                if (field.type == "i8") {
                    results.push_back(Value(static_cast<long long>(readStructValue<int8_t>(ptr))));
                } else if (field.type == "u8") {
                    results.push_back(Value(static_cast<long long>(readStructValue<uint8_t>(ptr))));
                } else if (field.type == "i16") {
                    results.push_back(Value(static_cast<long long>(readStructValue<int16_t>(ptr))));
                } else if (field.type == "u16") {
                    results.push_back(Value(static_cast<long long>(readStructValue<uint16_t>(ptr))));
                } else if (field.type == "i32") {
                    results.push_back(Value(static_cast<long long>(readStructValue<int32_t>(ptr))));
                } else if (field.type == "u32") {
                    results.push_back(Value(static_cast<long long>(readStructValue<uint32_t>(ptr))));
                } else if (field.type == "i64") {
                    results.push_back(Value(static_cast<long long>(readStructValue<int64_t>(ptr))));
                } else if (field.type == "u64") {
                    results.push_back(Value(static_cast<long long>(readStructValue<uint64_t>(ptr))));
                } else if (field.type == "ptr") {
                    results.push_back(Value(static_cast<long long>(readStructValue<uintptr_t>(ptr))));
                } else if (field.type == "f32") {
                    results.push_back(Value(static_cast<double>(readStructValue<float>(ptr))));
                } else if (field.type == "f64") {
                    results.push_back(Value(readStructValue<double>(ptr)));
                } else {
                    results.push_back(Value());
                }
            }
            });
            
            return Value::makeArray(results);
        }));

}
