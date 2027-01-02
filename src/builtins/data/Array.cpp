#include "runtime/objects/EZObjects.h"
#include "builtins/Builtins.h"
#include "runtime/RuntimeContext.h"
#include "runtime/Utf8.h"
#include "utils/MiniJson.h"
#include <stdexcept>
#include <string>
#include <vector>
#include <algorithm>
#include <functional>
#include <unordered_set>
#include <limits>
#include "runtime/NumberFormat.h"
#include <sstream>

namespace {
template<typename Edit>
bool editAt(EZArray& array, long long index, bool allowEnd, Edit edit) {
    const auto valid = [=](size_t size) {
        return index >= 0 && (static_cast<uint64_t>(index) < size ||
                              (allowEnd && static_cast<uint64_t>(index) == size));
    };
    // Avoid materializing a lazy range for an invalid index. Check again
    // under the writer lock in case a worker has since shortened the array.
    if (!valid(array.size())) return false;
    bool changed = false;
    array.modifyElements([&](auto& elements) {
        if (!valid(elements.size())) return;
        edit(elements, static_cast<size_t>(index));
        changed = true;
    });
    return changed;
}
} // namespace

void registerArrayBuiltins(RuntimeContext& interp) {
    interp.defineGlobal("len", Value::makeNativeFunction("len", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (args[0].isNil()) return Value(0LL);
                if (args[0].isString()) return Value(static_cast<long long>(ez_utf8::lengthChars(args[0].asString())));
                if (args[0].isArray()) return Value(static_cast<long long>(args[0].asArray().size()));
                if (args[0].isDictionary()) return Value(static_cast<long long>(args[0].asDictionary().size()));
                if (args[0].isBuffer()) return Value(static_cast<long long>(args[0].asBuffer().size()));
                if (args[0].isTuple()) return Value(static_cast<long long>(args[0].asTuple().size()));
                interp.runtimeError("len() expects string, array, dictionary, buffer, or tuple", 0, ""); return Value();
             }));

    interp.defineGlobal("push", Value::makeNativeFunction("push", 2,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isArray()) { interp.runtimeError("push() expects array as first argument", 0, ""); return Value(); }
                auto arr = args[0].asArrayPtr();
                arr->push_back(args[1]);
                return Value(arr);
            }));

    interp.defineGlobal("pop", Value::makeNativeFunction("pop", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isArray()) { interp.runtimeError("pop() expects array", 0, ""); return Value(); }
                Value last;
                if (!args[0].asArrayPtr()->tryPop(last)) {
                    interp.runtimeError("pop() on empty array", 0, "");
                    return Value();
                }
                return last;
            }));

    interp.defineGlobal("remove", Value::makeNativeFunction("remove", 2,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isArray()) { interp.runtimeError("remove() expects array as first argument", 0, ""); return Value(); }
                if (!args[1].isNumber()) { interp.runtimeError("remove() expects number index as second argument", 0, ""); return Value(); }
                auto& arr = *args[0].asArrayPtr();
                const auto index = args[1].asInteger();
                Value removed;
                const bool found = editAt(arr, index, false, [&](auto& elements, size_t offset) {
                    removed = std::move(elements[offset]);
                    elements.erase(elements.begin() + offset);
                });
                if (!found) interp.runtimeError("remove() index out of bounds", 0, "");
                return removed;
            }));

    interp.defineGlobal("insert", Value::makeNativeFunction("insert", 3,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isArray()) { interp.runtimeError("insert() expects array as first argument", 0, ""); return Value(); }
                if (!args[1].isNumber()) { interp.runtimeError("insert() expects number index as second argument", 0, ""); return Value(); }
                auto& arr = *args[0].asArrayPtr();
                const bool inserted = editAt(arr, args[1].asInteger(), true, [&](auto& elements, size_t offset) {
                    elements.insert(elements.begin() + offset, args[2]);
                });
                if (!inserted) {
                    interp.runtimeError("insert() index out of bounds", 0, "");
                    return Value();
                }
                return args[0];
            }));

    interp.defineGlobal("slice", Value::makeNativeFunction("slice", 3,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[1].isNumber() || !args[2].isNumber()) { interp.runtimeError("slice() expects numbers for start and end", 0, ""); return Value(); }
                int start = static_cast<int>(args[1].asNumber());
                int end = static_cast<int>(args[2].asNumber());
                
                if (args[0].isString()) {
                    const std::string& s = args[0].asString();
                    int len = static_cast<int>(ez_utf8::lengthChars(s));
                    if (start < 0) start = std::max(0, len + start);
                    if (end < 0) end = std::max(0, len + end);
                    if (start >= len) return Value("");
                    if (end > len) end = len;
                    if (start >= end) return Value("");
                    size_t byteStart = ez_utf8::charOffsetToByteOffset(s, start);
                    size_t byteEnd = ez_utf8::charOffsetToByteOffset(s, end);
                    return Value(s.substr(byteStart, byteEnd - byteStart));
                }
                if (args[0].isArray()) {
                    const auto& arr = args[0].asArray();
                    int len = static_cast<int>(arr.size());
                    if (start < 0) start = std::max(0, len + start);
                    if (end < 0) end = std::max(0, len + end);
                    if (start >= len) return Value::makeArray({});
                    if (end > len) end = len;
                    if (start >= end) return Value::makeArray({});
                    auto copy = arr.getElementsCopy(); return Value::makeArray(std::vector<Value>(copy.begin() + start, copy.begin() + end));
                }
                if (args[0].isTuple()) {
                    const auto& t = args[0].asTuple();
                    int len = static_cast<int>(t.size());
                    if (start < 0) start = std::max(0, len + start);
                    if (end < 0) end = std::max(0, len + end);
                    if (start >= len || start >= end) return Value::makeTuple({});
                    if (end > len) end = len;
                    std::vector<Value> sliced;
                    sliced.reserve(end - start);
                    for (int i = start; i < end; ++i) sliced.push_back(t[i]);
                    return Value::makeTuple(sliced);
                }
                interp.runtimeError("slice() expects string, array, or tuple", 0, ""); return Value();
             }));

    interp.defineGlobal("range", Value::makeNativeFunction("range", -1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (args.empty() || args.size() > 3) { interp.runtimeError("range() expects 1 to 3 arguments", 0, ""); return Value(); }
                long long start = 0, end = 0, step = 1;
                // Exact for integers (a double only carries 53 bits, so large bounds were
                // silently rounded), and a saturating conversion for floats -- casting an
                // out-of-range or NaN double straight to long long is undefined.
                auto toLL = [](const Value& v) -> long long {
                    if (v.isInteger()) return v.asInteger();
                    double d = v.asNumber();
                    if (d != d) return 0;
                    if (d >= 9.2e18) return 9200000000000000000LL;
                    if (d <= -9.2e18) return -9200000000000000000LL;
                    return static_cast<long long>(d);
                };
                if (args.size() == 1) {
                    if (!args[0].isNumber()) { interp.runtimeError("range() expects number", 0, ""); return Value(); }
                    end = toLL(args[0]);
                } else if (args.size() == 2) {
                    if (!args[0].isNumber() || !args[1].isNumber()) { interp.runtimeError("range() expects numbers", 0, ""); return Value(); }
                    start = toLL(args[0]);
                    end = toLL(args[1]);
                } else {
                    if (!args[0].isNumber() || !args[1].isNumber() || !args[2].isNumber()) { interp.runtimeError("range() expects numbers", 0, ""); return Value(); }
                    start = toLL(args[0]);
                    end = toLL(args[1]);
                    step = toLL(args[2]);
                    if (step == 0) { interp.runtimeError("range() step cannot be zero", 0, ""); return Value(); }
                }
                // Count in unsigned arithmetic so extreme bounds cannot overflow.
                unsigned long long count = 0;
                if (step > 0) {
                    if (start < end) {
                        unsigned long long span = static_cast<unsigned long long>(end) - static_cast<unsigned long long>(start);
                        count = (span - 1) / static_cast<unsigned long long>(step) + 1;
                    }
                } else {
                    if (start > end) {
                        unsigned long long span = static_cast<unsigned long long>(start) - static_cast<unsigned long long>(end);
                        // |step| without overflowing on INT64_MIN
                        unsigned long long ustep = static_cast<unsigned long long>(-(step + 1)) + 1ULL;
                        count = (span - 1) / ustep + 1;
                    }
                }
                if (count > static_cast<unsigned long long>(std::numeric_limits<size_t>::max()) ||
                    count > static_cast<unsigned long long>(std::numeric_limits<long long>::max())) {
                    interp.throwException("ValueError", "range() length exceeds the maximum supported integer", 0, "");
                    return Value();
                }
                return Value::makeRangeArray(start, step, static_cast<size_t>(count));
            }));

    interp.defineGlobal("contains", Value::makeNativeFunction("contains", 2,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (args[0].isString()) {
                    if (!args[1].isString()) { interp.runtimeError("contains() with string expects string to search for", 0, ""); return Value(); }
                    return Value(args[0].asString().find(args[1].asString()) != std::string::npos);
                }
                if (args[0].isArray()) {
                    const auto& arr = args[0].asArray();
                    for (const auto& elem : arr.getElementsCopy()) {
                        if (elem.equals(args[1])) return Value(true);
                    }
                    return Value(false);
                }
                if (args[0].isDictionary()) {
                    std::string key = args[1].toString();
                    auto dictPtr = args[0].asDictionaryPtr();
                    return Value(dictPtr->has(key));
                }
                if (args[0].isTuple()) {
                    const auto& t = args[0].asTuple();
                    for (size_t i = 0; i < t.size(); ++i) {
                        if (t[i].equals(args[1])) return Value(true);
                    }
                    return Value(false);
                }
                interp.runtimeError("contains() expects string, array, tuple, or dictionary", 0, ""); return Value();
             }));

    interp.defineGlobal("indexOf", Value::makeNativeFunction("indexOf", -1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (args.size() < 2 || args.size() > 3) {
                    interp.runtimeError("indexOf() expects 2 or 3 arguments", 0, ""); return Value();
                }
                if (args[0].isString()) {
                    if (!args[1].isString()) { interp.runtimeError("indexOf() with string expects string to search for", 0, ""); return Value(); }
                    size_t byteStart = 0;
                    if (args.size() == 3) {
                        if (!args[2].isNumber()) { interp.runtimeError("indexOf() start position must be a number", 0, ""); return Value(); }
                        double val = args[2].asNumber();
                        int len = static_cast<int>(ez_utf8::lengthChars(args[0].asString()));
                        int start = static_cast<int>(val);
                        if (start < 0) start = std::max(0, len + start);
                        size_t charStart = static_cast<size_t>(start);
                        byteStart = ez_utf8::charOffsetToByteOffset(args[0].asString(), charStart);
                    }
    
                    size_t pos = args[0].asString().find(args[1].asString(), byteStart);
                    if (pos == std::string::npos) return Value(-1.0);
                    size_t charPos = ez_utf8::byteOffsetToCharOffset(args[0].asString(), pos);
                    return Value(static_cast<double>(charPos));
                }
                if (args[0].isArray()) {
                    const auto& arr = args[0].asArray();
                    size_t startPos = 0;
                    if (args.size() == 3) {
                        if (!args[2].isNumber()) { interp.runtimeError("indexOf() start position must be a number", 0, ""); return Value(); }
                        double val = args[2].asNumber();
                        int len = static_cast<int>(arr.size());
                        int start = static_cast<int>(val);
                        if (start < 0) start = std::max(0, len + start);
                        startPos = static_cast<size_t>(start);
                    }
                    for (size_t i = startPos; i < arr.size(); i++) {
                        if (arr[i].equals(args[1])) return Value(static_cast<double>(i));
                    }
                    return Value(-1.0);
                }
                if (args[0].isTuple()) {
                    const auto& t = args[0].asTuple();
                    size_t startPos = 0;
                    if (args.size() == 3) {
                        if (!args[2].isNumber()) { interp.runtimeError("indexOf() start position must be a number", 0, ""); return Value(); }
                        double val = args[2].asNumber();
                        int len = static_cast<int>(t.size());
                        int start = static_cast<int>(val);
                        if (start < 0) start = std::max(0, len + start);
                        startPos = static_cast<size_t>(start);
                    }
                    for (size_t i = startPos; i < t.size(); i++) {
                        if (t[i].equals(args[1])) return Value(static_cast<double>(i));
                    }
                    return Value(-1.0);
                }
                interp.runtimeError("indexOf() expects string, array, or tuple", 0, ""); return Value();
             }));

    interp.defineGlobal("reverse", Value::makeNativeFunction("reverse", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (args[0].isString()) {
                    // Reverse characters, not bytes. std::reverse on the raw bytes
                    // turned "café" into the byte sequence 169 195 102 97 99 -- a
                    // valid string in, an invalid one out, because it flipped the
                    // two bytes of é against each other.
                    return Value(ez_utf8::reverseChars(args[0].asString()));
                }
                if (args[0].isArray()) {
                    auto arr = args[0].asArray().getElementsCopy(); std::reverse(arr.begin(), arr.end()); return Value::makeArray(arr);
                }
                interp.runtimeError("reverse() expects string or array", 0, ""); return Value();
             }));

    interp.defineGlobal("sort", Value::makeNativeFunction("sort", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isArray()) { interp.runtimeError("sort() expects array", 0, ""); return Value(); }
                auto arr = args[0].asArray().getElementsCopy();
                if (args.size() >= 2) {
                    // sort(array, compare): compare(a, b) returns a negative number when a
                    // belongs before b. A stable merge sort never reads out of range, even
                    // for a comparator that is not a consistent ordering (std::sort would).
                    const Value& cmp = args[1];
                    if (!cmp.isCallable()) { interp.runtimeError("sort() expects a function as second argument", 0, ""); return Value(); }
                    std::vector<Value> tmp(arr.size());
                    auto before = [&](const Value& a, const Value& b) {
                        Value r = interp.callFunction(cmp, {a, b}, 0, "sort");
                        return r.isNumber() && r.asNumber() < 0;
                    };
                    std::function<void(size_t, size_t)> mergeSort = [&](size_t lo, size_t hi) {
                        if (hi - lo < 2) return;
                        size_t mid = lo + (hi - lo) / 2;
                        mergeSort(lo, mid); mergeSort(mid, hi);
                        size_t i = lo, j = mid, k = lo;
                        while (i < mid && j < hi) tmp[k++] = before(arr[j], arr[i]) ? arr[j++] : arr[i++];
                        while (i < mid) tmp[k++] = arr[i++];
                        while (j < hi) tmp[k++] = arr[j++];
                        for (size_t n = lo; n < hi; ++n) arr[n] = tmp[n];
                    };
                    mergeSort(0, arr.size());
                    return Value::makeArrayCopy(arr);
                }
                std::sort(arr.begin(), arr.end(), [](const Value& a, const Value& b) {
                    if (a.isNumber() && b.isNumber()) return a.asNumber() < b.asNumber();
                    return a.toString() < b.toString();
                });
                return Value::makeArrayCopy(arr);
            }));

    interp.defineGlobal("enumerate", Value::makeNativeFunction("enumerate", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isArray()) { interp.runtimeError("enumerate() expects array", 0, ""); return Value(); }
                auto elems = args[0].asArray().getElementsCopy();
                std::vector<Value> out;
                out.reserve(elems.size());
                for (size_t i = 0; i < elems.size(); ++i) {
                    out.push_back(Value::makeArray({Value(static_cast<long long>(i)), elems[i]}));
                }
                return Value::makeArray(out);
            }));

    interp.defineGlobal("zip", Value::makeNativeFunction("zip", 2,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isArray() || !args[1].isArray()) {
                    interp.runtimeError("zip() expects two arrays", 0, "");
                    return Value();
                }
                auto a = args[0].asArray().getElementsCopy();
                auto b = args[1].asArray().getElementsCopy();
                size_t n = std::min(a.size(), b.size());
                std::vector<Value> out;
                out.reserve(n);
                for (size_t i = 0; i < n; ++i) {
                    out.push_back(Value::makeArray({a[i], b[i]}));
                }
                return Value::makeArray(out);
            }));

    interp.defineGlobal("flat", Value::makeNativeFunction("flat", -1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (args.empty() || args.size() > 2 || !args[0].isArray()) {
                    interp.runtimeError("flat() expects (array[, depth])", 0, "");
                    return Value();
                }
                long long depth = 1;
                if (args.size() == 2) {
                    if (!args[1].isNumber()) { interp.runtimeError("flat() depth must be a number", 0, ""); return Value(); }
                    // Compare as doubles: casting 1e10 or NaN to int is undefined and
                    // used to turn "flatten everything" into "flatten nothing".
                    const double requested = args[1].asNumber();
                    if (requested != requested || requested < 0) depth = 0;
                    else if (requested > 1e9) depth = 1000000000;
                    else depth = static_cast<long long>(requested);
                }
                // Iterative, with the arrays on the current path tracked. The recursive
                // version overflowed the C++ stack (SIGSEGV) on deeply nested arrays and
                // on an array containing itself.
                struct Frame { std::vector<Value> items; size_t next; long long left; const void* id; };
                std::vector<Value> out;
                std::vector<Frame> stack;
                std::unordered_set<const void*> onPath;
                const void* rootId = &args[0].asArray();
                onPath.insert(rootId);
                stack.push_back({args[0].asArray().getElementsCopy(), 0, depth, rootId});
                while (!stack.empty()) {
                    Frame& top = stack.back();
                    if (top.next >= top.items.size()) {
                        onPath.erase(top.id);
                        stack.pop_back();
                        continue;
                    }
                    Value item = top.items[top.next++];
                    if (top.left > 0 && item.isArray()) {
                        const void* id = &item.asArray();
                        if (onPath.count(id)) {
                            interp.runtimeError("flat() found an array that contains itself", 0, "");
                            return Value();
                        }
                        onPath.insert(id);
                        const long long left = top.left - 1;
                        stack.push_back({item.asArray().getElementsCopy(), 0, left, id});
                    } else {
                        out.push_back(std::move(item));
                    }
                }
                return Value::makeArray(out);
            }));

    interp.defineGlobal("unique", Value::makeNativeFunction("unique", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isArray()) { interp.runtimeError("unique() expects array", 0, ""); return Value(); }
                auto elems = args[0].asArray().getElementsCopy();
                std::vector<Value> out;
                // Numbers, strings, booleans and nil are looked up in a hash set (the
                // old all-pairs scan took 2+ seconds for 30,000 distinct numbers); only
                // arrays, dictionaries and other containers are compared with equals().
                std::unordered_set<std::string> seenKeys;
                std::vector<Value> containers;
                for (const auto& elem : elems) {
                    std::string key;
                    if (elem.isNil()) key = "z";
                    else if (elem.isBool()) key = elem.asBool() ? "b1" : "b0";
                    else if (elem.isInteger()) key = "n" + std::to_string(elem.asInteger());
                    else if (elem.isNumber()) key = "n" + formatDouble(elem.asNumber());
                    else if (elem.isString()) key = "s" + elem.asString();
                    if (!key.empty()) {
                        if (seenKeys.insert(key).second) out.push_back(elem);
                        continue;
                    }
                    bool seen = false;
                    for (const auto& existing : containers) {
                        if (existing.equals(elem)) { seen = true; break; }
                    }
                    if (!seen) { containers.push_back(elem); out.push_back(elem); }
                }
                return Value::makeArray(out);
            }));

}
