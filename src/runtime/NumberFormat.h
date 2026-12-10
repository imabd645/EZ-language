#pragma once

#include <charconv>
#include <cmath>
#include <string>

// Text form of an EZ float, shared by str(), `out`, constant folding and to_json
// so they cannot drift apart. Whole numbers print without a fraction ("5"), and
// everything else prints the shortest text that parses back to the same double
// (3.141592653589793, 0.30000000000000004). The old `ostream << double` default
// kept only 6 significant digits, so str(1/3) was "0.333333" and a value like
// 1234567.891 printed as "1.23457e+06".
inline std::string formatDouble(double d) {
    if (std::isnan(d)) return "nan";
    if (std::isinf(d)) return d < 0 ? "-inf" : "inf";
    if (d >= -9.2e18 && d <= 9.2e18 && d == static_cast<double>(static_cast<long long>(d))) {
        return std::to_string(static_cast<long long>(d));
    }
    char buf[40];
    auto result = std::to_chars(buf, buf + sizeof(buf), d);
    return std::string(buf, result.ptr);
}
