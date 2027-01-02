#include "runtime/objects/EZObjects.h"
#include "builtins/Builtins.h"
#include "runtime/RuntimeContext.h"
#include "runtime/Utf8.h"

#include <string>
#include <vector>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <regex>
#include <sstream>
#include <iomanip>

namespace {
template<typename Sequence>
Value joinValues(const Sequence& items, const std::string& delimiter) {
    std::string result;
    for (size_t i = 0; ; ++i) {
        // Read the element and test for the end under one lock. Release it
        // before formatting nested values, which may refer back to items.
        Value item;
        if (!items.tryGet(i, item)) break;
        if (i > 0) result += delimiter;
        if (const auto* text = std::get_if<ShortString>(&item.m_data)) {
            result.append(text->data, text->length);
        } else if (const auto* stored = std::get_if<Value::StringPtr>(&item.m_data)) {
            result += **stored;
        } else {
            result += item.toString();
        }
    }
    return Value(result);
}
} // namespace

void registerStringBuiltins(RuntimeContext& interp) {
    interp.defineGlobal("substr", Value::makeNativeFunction("substr", 3,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString()) { interp.runtimeError("substr() expects string as first argument", 0, ""); return Value(); }
                if (!args[1].isNumber() || !args[2].isNumber()) { interp.runtimeError("substr() expects numbers for start and length", 0, ""); return Value(); }
                const std::string& str = args[0].asString();
                int charStart = static_cast<int>(args[1].asNumber());
                int charLen = static_cast<int>(args[2].asNumber());
                
                int totalChars = static_cast<int>(ez_utf8::lengthChars(str));
                if (charStart < 0) charStart = 0;
                if (charStart >= totalChars) return Value("");
                if (charLen < 0) charLen = 0;
                
                size_t byteStart = ez_utf8::charOffsetToByteOffset(str, charStart);
                size_t byteEnd = ez_utf8::charOffsetToByteOffset(str, charStart + charLen);
                
                return Value(str.substr(byteStart, byteEnd - byteStart));
            }));

    interp.defineGlobal("split", Value::makeNativeFunction("split", 2,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString() || !args[1].isString()) { interp.runtimeError("split() expects two strings", 0, ""); return Value(); }
                const std::string& str = args[0].asString();
                const std::string& delim = args[1].asString();
                std::vector<Value> result;
                
                if (delim.empty()) {
                    size_t i = 0;
                    while (i < str.size()) {
                        size_t start = i;
                        size_t n = ez_utf8::seqLen((unsigned char)str[i]);
                        if (n == 1 || !ez_utf8::validAt(str, i, n)) n = 1;
                        result.push_back(Value(str.substr(start, n)));
                        i = start + n;
                    }
                } else {
                    size_t start = 0;
                    size_t end = str.find(delim);
                    while (end != std::string::npos) {
                        result.push_back(Value(str.substr(start, end - start)));
                        start = end + delim.length();
                        end = str.find(delim, start);
                    }
                    result.push_back(Value(str.substr(start)));
                }
                return Value::makeArray(result);
            }));

    interp.defineGlobal("join", Value::makeNativeFunction("join", 2,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isArray() && !args[0].isTuple()) { interp.runtimeError("join() expects array or tuple as first argument", 0, ""); return Value(); }
                if (!args[1].isString()) { interp.runtimeError("join() expects string as delimiter", 0, ""); return Value(); }
                const auto delim = args[1].asString();
                if (args[0].isArray()) return joinValues(args[0].asArray(), delim);
                return joinValues(args[0].asTuple(), delim);
            }));

    interp.defineGlobal("bytesToString", Value::makeNativeFunction("bytesToString", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isArray()) { interp.runtimeError("bytesToString() expects an array", 0, ""); return Value(); }
                const auto& arr = args[0].asArray();
                std::string result;
                result.reserve(arr.size());
                for (const Value& v : arr.getElementsCopy()) {
                    if (!v.isNumber()) { interp.runtimeError("bytesToString() expects array of integers (0-255)", 0, ""); return Value(); }
                    long long b = v.isInteger() ? v.asInteger() : (long long)v.asFloat();
                    result += static_cast<char>(b & 0xFF);
                }
                return Value(result);
            }));

    interp.defineGlobal("upper", Value::makeNativeFunction("upper", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString()) { interp.runtimeError("upper() expects string", 0, ""); return Value(); }
                return Value(ez_utf8::upperChars(args[0].asString()));
            }));

    interp.defineGlobal("toUpper", Value::makeNativeFunction("toUpper", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString()) { interp.runtimeError("toUpper() expects string", 0, ""); return Value(); }
                return Value(ez_utf8::upperChars(args[0].asString()));
            }));

    interp.defineGlobal("lower", Value::makeNativeFunction("lower", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString()) { interp.runtimeError("lower() expects string", 0, ""); return Value(); }
                return Value(ez_utf8::lowerChars(args[0].asString()));
            }));

    interp.defineGlobal("toLower", Value::makeNativeFunction("toLower", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString()) { interp.runtimeError("toLower() expects string", 0, ""); return Value(); }
                return Value(ez_utf8::lowerChars(args[0].asString()));
            }));

    interp.defineGlobal("trim", Value::makeNativeFunction("trim", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString()) { interp.runtimeError("trim() expects string", 0, ""); return Value(); }
                std::string s = args[0].asString();
                s.erase(0, s.find_first_not_of(" \t\n\r"));
                s.erase(s.find_last_not_of(" \t\n\r") + 1);
                return Value(s);
            }));

    interp.defineGlobal("replace", Value::makeNativeFunction("replace", 3,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString() || !args[1].isString() || !args[2].isString()) { interp.runtimeError("replace() expects three strings", 0, ""); return Value(); }
                std::string s = args[0].asString();
                const std::string& from = args[1].asString();
                const std::string& to = args[2].asString();
                if (from.empty()) return Value(s);
                size_t pos = 0;
                while ((pos = s.find(from, pos)) != std::string::npos) {
                    s.replace(pos, from.length(), to);
                    pos += to.length();
                }
                return Value(s);
            }));

    interp.defineGlobal("startsWith", Value::makeNativeFunction("startsWith", 2,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString() || !args[1].isString()) { interp.runtimeError("startsWith() expects two strings", 0, ""); return Value(); }
                const std::string& str = args[0].asString();
                const std::string& prefix = args[1].asString();
                if (prefix.length() > str.length()) return Value(false);
                return Value(str.compare(0, prefix.length(), prefix) == 0);
            }));

    interp.defineGlobal("endsWith", Value::makeNativeFunction("endsWith", 2,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString() || !args[1].isString()) { interp.runtimeError("endsWith() expects two strings", 0, ""); return Value(); }
                const std::string& str = args[0].asString();
                const std::string& suffix = args[1].asString();
                if (suffix.length() > str.length()) return Value(false);
                return Value(str.compare(str.length() - suffix.length(), suffix.length(), suffix) == 0);
            }));

    interp.defineGlobal("ord", Value::makeNativeFunction("ord", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString()) { interp.runtimeError("ord() expects string", 0, ""); return Value(); }
                std::string s = args[0].asString();
                if (s.empty()) return Value(0LL);
                // The Unicode code point, not the first byte. Returning the lead
                // byte made ord("é") 195 -- a value that is not the character and
                // that chr() could not turn back into it. ASCII is unaffected.
                size_t i = 0;
                return Value((long long)ez_utf8::decode(s, i));
            }));

    interp.defineGlobal("chr", Value::makeNativeFunction("chr", 1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isNumber()) { interp.runtimeError("chr() expects a number", 0, ""); return Value(); }
                double raw = args[0].asNumber();
                if (raw < 0 || raw > 1114111.0) {
                    interp.runtimeError("chr() expects a code point between 0 and 1114111", 0, "");
                    return Value();
                }
                // Encode as UTF-8 rather than writing the low byte. chr(233) used to
                // produce the single byte 233, which is not valid UTF-8 on its own,
                // so any non-ASCII code point yielded a broken string.
                std::string out;
                if (!ez_utf8::encode((uint32_t)raw, out)) {
                    interp.runtimeError("chr() cannot encode code point " +
                                        std::to_string((long long)raw) +
                                        " (surrogate halves are not characters)", 0, "");
                    return Value();
                }
                return Value(out);
            }));

    interp.defineGlobal("substring", Value::makeNativeFunction("substring", -1,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (args.size() < 2 || args.size() > 3) { interp.runtimeError("substring() expects 2 or 3 arguments", 0, ""); return Value(); }
                if (!args[0].isString()) { interp.runtimeError("substring() first arg must be string", 0, ""); return Value(); }
                if (!args[1].isNumber()) { interp.runtimeError("substring() start must be number", 0, ""); return Value(); }
                
                std::string s = args[0].asString();
                // Do the arithmetic in long long and clamp the doubles first: casting
                // an out-of-range double to int is undefined, and `totalChars - start`
                // overflowed for start == INT_MIN.
                auto clampLL = [](double d) -> long long {
                    if (d != d) return 0;
                    if (d >= 9.2e18) return 9200000000000000000LL;
                    if (d <= -9.2e18) return -9200000000000000000LL;
                    return static_cast<long long>(d);
                };
                const long long totalChars = static_cast<long long>(ez_utf8::lengthChars(s));
                long long start = clampLL(args[1].asNumber());
                long long len = (args.size() == 3 && args[2].isNumber()) ? clampLL(args[2].asNumber()) : totalChars - (start < 0 ? 0 : start);

                if (start < 0) start = 0;
                if (start > totalChars) return Value("");
                if (len < 0) len = 0;
                if (len > totalChars - start) len = totalChars - start;
                
                size_t byteStart = ez_utf8::charOffsetToByteOffset(s, static_cast<size_t>(start));
                size_t byteEnd = ez_utf8::charOffsetToByteOffset(s, static_cast<size_t>(start + len));
                
                return Value(s.substr(byteStart, byteEnd - byteStart));
            }));

    auto padHelper = [](const std::string& s, size_t targetLen, const std::string& padStr, bool atStart) -> std::string {
        size_t curLen = ez_utf8::lengthChars(s);
        if (curLen >= targetLen || padStr.empty()) return s;
        size_t needed = targetLen - curLen;
        size_t padChars = ez_utf8::lengthChars(padStr);
        // Whole repeats plus a partial one, computed up front. Re-measuring the
        // growing padding on every pass was quadratic (a 2e9 target never finished).
        std::string padding;
        const size_t whole = needed / padChars;
        padding.reserve(whole * padStr.size());
        for (size_t i = 0; i < whole; ++i) padding += padStr;
        size_t rem = needed - whole * padChars;
        if (rem > 0) {
            size_t cutByte = ez_utf8::charOffsetToByteOffset(padStr, rem);
            padding += padStr.substr(0, cutByte);
        }
        return atStart ? (padding + s) : (s + padding);
    };

    interp.defineGlobal("padStart", Value::makeNativeFunction("padStart", -1,
            [padHelper](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (args.size() < 2 || args.size() > 3 || !args[0].isString() || !args[1].isNumber()) {
                    interp.runtimeError("padStart() expects (str, targetLength[, padString])", 0, "");
                    return Value();
                }
                const double wanted = args[1].asNumber();
                if (!(wanted <= 1e9)) { // also rejects NaN; casting those to int was undefined
                    interp.throwException("ValueError", "pad target length is too large", 0, "");
                    return Value();
                }
                int target = static_cast<int>(wanted);
                if (target <= 0) return args[0];
                std::string pad = (args.size() == 3) ? args[2].toString() : " ";
                return Value(padHelper(args[0].asString(), static_cast<size_t>(target), pad, true));
            }));

    interp.defineGlobal("padEnd", Value::makeNativeFunction("padEnd", -1,
            [padHelper](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (args.size() < 2 || args.size() > 3 || !args[0].isString() || !args[1].isNumber()) {
                    interp.runtimeError("padEnd() expects (str, targetLength[, padString])", 0, "");
                    return Value();
                }
                const double wanted = args[1].asNumber();
                if (!(wanted <= 1e9)) { // also rejects NaN; casting those to int was undefined
                    interp.throwException("ValueError", "pad target length is too large", 0, "");
                    return Value();
                }
                int target = static_cast<int>(wanted);
                if (target <= 0) return args[0];
                std::string pad = (args.size() == 3) ? args[2].toString() : " ";
                return Value(padHelper(args[0].asString(), static_cast<size_t>(target), pad, false));
            }));

    interp.defineGlobal("repeatStr", Value::makeNativeFunction("repeatStr", 2,
            [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
                if (!args[0].isString() || !args[1].isNumber()) {
                    interp.runtimeError("repeatStr() expects (str, count)", 0, "");
                    return Value();
                }
                long long count = args[1].asInteger();
                if (count < 0) {
                    interp.throwException("ValueError", "repeatStr() count must be non-negative", 0, "");
                    return Value();
                }
                const std::string& s = args[0].asString();
                // Same 64 MiB bound as the `*` operator; 2 GiB let one call take the
                // process down with an out-of-memory kill.
                if (!s.empty() && static_cast<unsigned long long>(count) > (64ULL << 20) / s.size()) {
                    interp.throwException("ValueError", "repeatStr() result would be larger than 64 MiB", 0, "");
                    return Value();
                }
                if (s.empty()) return Value(std::string());
                std::string out;
                out.reserve(s.size() * static_cast<size_t>(count));
                for (long long i = 0; i < count; ++i) out += s;
                return Value(out);
            }));

}
