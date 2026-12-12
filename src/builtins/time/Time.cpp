#include "runtime/RuntimeContext.h"
#include "runtime/Value.h"
#include <string>
#include <vector>
#include <chrono>
#include <thread>

void registerTimeBuiltins(RuntimeContext& interp) {
    interp.defineGlobal("clock", Value::makeNativeFunction("clock", 0,
        [](RuntimeContext& interp, const std::vector<Value>&) -> Value {
            auto now = std::chrono::system_clock::now();
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                now.time_since_epoch()
            ).count();
            return Value((double)ms);
        }));

    interp.defineGlobal("stop", Value::makeNativeFunction("stop", 1,
        [](RuntimeContext& interp, const std::vector<Value>& args) -> Value {
            if (!args[0].isNumber()) { interp.runtimeError("stop() expects number", 0, ""); return Value(); }
            GCSafeRegion safe;   // sleeping: see wait()
            // Saturate instead of `(int)` -- an out-of-range or NaN double cast to int is
            // undefined. NaN and non-positive durations return immediately; 1e12 ms
            // (~31 years) is the ceiling so sleep_for's internal ns conversion can't overflow.
            double d = args[0].asNumber();
            if (!(d > 0)) return Value();
            std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<long long>(d < 1e12 ? d : 1e12)));
            return Value();
        }));
}
