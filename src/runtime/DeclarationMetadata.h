#pragma once

#include <atomic>
#include <cstdint>
#include <string>

struct DeclarationMetadata {
    bool deprecated = false;
    std::string deprecatedMessage;
    bool unsafe = false;
    std::string unsafeReason;
    bool unstable = false;
    std::string unstableReason;
    std::string platform;
    std::atomic<std::uint8_t> emittedWarnings{0};

    bool markWarningEmitted(std::uint8_t bit) {
        std::uint8_t current = emittedWarnings.load(std::memory_order_relaxed);
        while ((current & bit) == 0) {
            if (emittedWarnings.compare_exchange_weak(
                    current, static_cast<std::uint8_t>(current | bit),
                    std::memory_order_relaxed, std::memory_order_relaxed)) {
                return true;
            }
        }
        return false;
    }
};

constexpr std::uint8_t EZ_WARNING_DEPRECATED = 1u << 0;
constexpr std::uint8_t EZ_WARNING_UNSAFE = 1u << 1;
constexpr std::uint8_t EZ_WARNING_UNSTABLE = 1u << 2;
constexpr std::uint8_t EZ_WARNING_PLATFORM = 1u << 3;
