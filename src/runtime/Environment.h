#ifndef ENVIRONMENT_H
#define ENVIRONMENT_H

#include <memory>
#include <string>
#include <unordered_map>
#include <deque>
#include <stdexcept>
#include <shared_mutex>
#include <atomic>
#include "runtime/Value.h"

class RuntimeError : public std::runtime_error {
public:
    int line;
    Value value;
    RuntimeError(const std::string& message, int line = 0, Value val = Value())
        : std::runtime_error(message), line(line), value(val) {}
};

class Environment : public std::enable_shared_from_this<Environment> {
public:
    std::shared_ptr<Environment> parent;
    // Name-addressed globals. This holds host-registered builtins and values
    // that use LOAD_GLOBAL/STORE_GLOBAL (for example static variables and the
    // module cache). It is not a mirror of globalSlots after compilation.
    std::unordered_map<std::string, Value> variables;
    mutable std::shared_mutex mutex;
    bool isStatic = false;

    // Compiler-addressed globals, shared across VMs for fast O(1) access.
    // These are a separate address space from `variables`: initialization
    // seeds slots from same-named host globals, but later slot writes do not
    // update the name map. Bytecode that needs persistent name-based lookup
    // must use LOAD_GLOBAL/STORE_GLOBAL instead of the slot opcodes.
    std::vector<Value> globalSlots;
    std::vector<std::string> globalSlotNames;
    mutable std::shared_mutex slotMutex;
    std::atomic<bool> globalSlotsNeedSynchronization{false};

    // Set by the first VM that populates this environment with the builtins.
    // Every spawn()/async worker VM shares the environment, which already holds
    // them; re-registering from each worker re-ran every register*Builtins() on
    // the new thread, racing on process-wide state (e.g. the g_* class
    // shared_ptrs in Sockets.cpp) and replacing the builtin objects the other
    // threads were using.
    std::atomic<bool> builtinsRegistered{false};

    // Must be enabled before another VM can access this environment from a
    // concurrent thread. Runtime thread/task launch paths call this before
    // starting or scheduling that work.
    void enableGlobalSlotSynchronization() noexcept {
        globalSlotsNeedSynchronization.store(true, std::memory_order_release);
    }

    // Shared Caches for the entire process (across all async VMs)
    std::unordered_map<void*, std::shared_ptr<struct BytecodeFunction>> compiledFunctionCache; // Key is EZFunction*
    std::unordered_map<std::string, std::deque<long long>> rateLimiterRegistry;
    mutable std::shared_mutex registryMutex;

    Environment() : parent(nullptr), version(0) {}
    explicit Environment(std::shared_ptr<Environment> parent, bool isStatic = false)
        : parent(parent), isStatic(isStatic), version(0) {}
    ~Environment();

    uint64_t version = 0;

    // traverse() — called by CycleCollector to enumerate outgoing Value refs
    void traverse(const ValueVisitor& visit) const {
        std::shared_lock<std::shared_mutex> lock(mutex);
        for (const auto& [k, v] : variables) visit(v);
        // Note: 'parent' is a shared_ptr<Environment>, not a Value —
        // the cycle collector tracks Environment separately if needed.
        // Environment cycles (scope chains) are broken naturally when
        // the VM unwinds frames. No Environment objects are tracked by
        // CycleCollector — only Value containers are.
    }

    // Define a new variable in current scope
    void define(const std::string& name, const Value& value) {
        std::unique_lock<std::shared_mutex> lock(mutex);
        variables[name] = value;
        version++;
    }

    // Get a variable (walks up parent chain)
    Value get(const std::string& name, int line = 0) const {
        std::shared_lock<std::shared_mutex> lock(mutex);
        auto it = variables.find(name);
        if (it != variables.end()) {
            return it->second;
        }

        if (parent) {
            return parent->get(name, line);
        }

        return Value(); // Return nil, let Interpreter handle undefined error
    }

    // Get a variable, returning true if it exists
    bool getIfExists(const std::string& name, Value& outValue) const {
        std::shared_lock<std::shared_mutex> lock(mutex);
        auto it = variables.find(name);
        if (it != variables.end()) {
            outValue = it->second;
            return true;
        }

        if (parent) {
            return parent->getIfExists(name, outValue);
        }

        return false;
    }

    // Check if variable exists
    bool contains(const std::string& name) const {
        std::shared_lock<std::shared_mutex> lock(mutex);
        if (variables.find(name) != variables.end()) {
            return true;
        }
        if (parent) {
            return parent->contains(name);
        }
        return false;
    }

    std::vector<std::string> getAllNames() const {
        std::vector<std::string> names;
        std::shared_lock<std::shared_mutex> lock(mutex);
        for (const auto& [k, v] : variables) names.push_back(k);
        return names;
    }

    // Assign to existing variable (walks up parent chain)
    void assign(const std::string& name, const Value& value, int line = 0) {
        {
            std::unique_lock<std::shared_mutex> lock(mutex);
            auto it = variables.find(name);
            if (it != variables.end()) {
                it->second = value;
                return;
            }
        } // Release lock before recursing or defining

        if (parent) {
            parent->assign(name, value, line);
            return;
        }

        define(name, value); // define() handles its own lock
    }

    // Create a child scope
    std::shared_ptr<Environment> createChild();
};

#endif // ENVIRONMENT_H
