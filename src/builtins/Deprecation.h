#pragma once

#include <iostream>
#include <mutex>
#include <string>
#include <unordered_set>

inline void emitWarningOnce(const std::string& key, const std::string& message) {
    static std::mutex warningMutex;
    static std::unordered_set<std::string> emittedWarnings;
    std::lock_guard<std::mutex> lock(warningMutex);
    if (emittedWarnings.insert(key).second) {
        std::cerr << "Warning: " << message << '\n';
    }
}
