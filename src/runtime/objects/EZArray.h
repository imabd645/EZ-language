#ifndef EZARRAY_H
#define EZARRAY_H

#include "runtime/Value.h"
#include "RecursiveTeardown.h"
#include "utils/WrapArith.h"
#include <vector>
#include <string>
#include <unordered_map>
#include <memory>
#include <shared_mutex>
#include <mutex>
#include <cstdint>
#include <stdexcept>

#if defined(__MINGW32__) && defined(_GLIBCXX_USE_PTHREAD_RWLOCK_T)
#include <pthread.h>
#include <system_error>

// With winpthreads, a default std::shared_mutex starts with a lazy
// PTHREAD_RWLOCK_INITIALIZER. Two workers can be the first users of a
// freshly published array. Initialize its lock before either can see it
// and release the winpthreads resources when the array dies.
class EZArrayMutex {
    pthread_rwlock_t mutex;

    static void check(int error) {
        if (error) throw std::system_error(error, std::generic_category());
    }

public:
    EZArrayMutex() { check(pthread_rwlock_init(&mutex, nullptr)); }
    ~EZArrayMutex() { pthread_rwlock_destroy(&mutex); }
    EZArrayMutex(const EZArrayMutex&) = delete;
    EZArrayMutex& operator=(const EZArrayMutex&) = delete;

    void lock() { check(pthread_rwlock_wrlock(&mutex)); }
    void lock_shared() { check(pthread_rwlock_rdlock(&mutex)); }
    void unlock() noexcept { pthread_rwlock_unlock(&mutex); }
    void unlock_shared() noexcept { unlock(); }
};
#else
using EZArrayMutex = std::shared_mutex;
#endif

struct EZArray {
    mutable EZArrayMutex array_mutex;

private:
    std::vector<Value> elements;
    bool rangeBacked = false;
    long long rangeStart = 0;
    long long rangeStep = 1;
    size_t rangeCount = 0;

    // A range is O(1) to create, iterate, index and measure, but turning it into
    // real storage costs 16+ bytes per element. Refuse absurd conversions with a
    // catchable error instead of letting a builtin run the process out of memory
    // (range(0, 1000000000) followed by sort/push/join).
    static constexpr size_t kMaxMaterializedRange = 50000000;

    void checkMaterializableLocked() const {
        if (rangeBacked && rangeCount > kMaxMaterializedRange) {
            throw std::length_error(
                "range of " + std::to_string(rangeCount) + " elements is too large to convert to an array (limit " +
                std::to_string(kMaxMaterializedRange) + "); iterate it with `get` instead");
        }
    }

    void materializeLocked() {
        if (!rangeBacked) return;
        checkMaterializableLocked();
        std::vector<Value> materialized;
        materialized.reserve(rangeCount);
        for (size_t i = 0; i < rangeCount; ++i) {
            materialized.emplace_back(
                ezarith::wrapRangeValue(rangeStart, rangeStep, i));
        }
        elements = std::move(materialized);
        rangeBacked = false;
        rangeCount = 0;
    }

public:
    EZArray(const std::vector<Value>& e = {}) : elements(e) {}
    EZArray(long long start, long long step, size_t count)
        : rangeBacked(true), rangeStart(start), rangeStep(step), rangeCount(count) {}

    // See RecursiveTeardown.h: without this, a long singly-owned chain of
    // nested arrays (e.g. `arr = [arr]` in a loop -- a "linked list" built
    // out of 1-element arrays) recurses one C++ stack frame per level when
    // the outermost array is finally destroyed, and can crash the whole
    // interpreter with a bare segfault for an entirely ordinary-looking size.
    ~EZArray() {
        std::vector<Value*> children;
        children.reserve(elements.size());
        for (Value& e : elements) children.push_back(&e);
        ezIterativelyReleaseChildren(std::move(children));
    }

    // Used by RecursiveTeardownImpl.h's teardown helper, which is a free
    // function and so can't reach the private `elements` member directly.
    void appendChildPointers(std::vector<Value*>& out) {
        for (Value& e : elements) out.push_back(&e);
    }

    void traverse(const ValueVisitor& visit) const {
        std::shared_lock<EZArrayMutex> lk(array_mutex);
        if (rangeBacked) return;
        for (const Value& v : elements) visit(v);
    }

    size_t size() const { 
        std::shared_lock<EZArrayMutex> lk(array_mutex);
        return rangeBacked ? rangeCount : elements.size();
    }
    // Report the length from the same snapshot as the failed read, even if
    // another worker resizes the array before the VM constructs its error.
    bool tryGet(uint64_t index, Value& value, size_t* sizeOnMiss = nullptr) const {
        std::shared_lock<EZArrayMutex> lk(array_mutex);
        const size_t length = rangeBacked ? rangeCount : elements.size();
        if (index >= length) {
            if (sizeOnMiss) *sizeOnMiss = length;
            return false;
        }
        const auto offset = static_cast<size_t>(index);
        if (rangeBacked) {
            value = Value(ezarith::wrapRangeValue(rangeStart, rangeStep, offset));
        } else {
            value = elements[offset];
        }
        return true;
    }
    bool empty() const { 
        std::shared_lock<EZArrayMutex> lk(array_mutex);
        return rangeBacked ? rangeCount == 0 : elements.empty();
    }
    void push_back(const Value& v) { 
        std::unique_lock<EZArrayMutex> lk(array_mutex);
        materializeLocked();
        elements.push_back(v); 
    }
    // Return the exact element removed under the writer lock. A nil element
    // is a successful pop, so signal exhaustion separately.
    bool tryPop(Value& result) {
        std::unique_lock<EZArrayMutex> lk(array_mutex);
        if (rangeBacked) {
            if (rangeCount == 0) return false;
            result = Value(ezarith::wrapRangeValue(rangeStart, rangeStep, --rangeCount));
            return true;
        }
        if (elements.empty()) return false;
        result = std::move(elements.back());
        elements.pop_back();
        // Keep small stacks ready for reuse. Release a large backing buffer
        // only on the final pop so no live elements need to move.
        constexpr size_t releaseCapacity = 4096;
        if (elements.empty() && elements.capacity() >= releaseCapacity) {
            std::vector<Value>().swap(elements);
        }
        return true;
    }
    void resize(size_t newSize) { 
        std::unique_lock<EZArrayMutex> lk(array_mutex);
        if (rangeBacked && newSize <= rangeCount) {
            rangeCount = newSize;
            return;
        }
        materializeLocked();
        elements.resize(newSize); 
    }
    Value back() const { 
        std::shared_lock<EZArrayMutex> lk(array_mutex);
        if (rangeBacked) {
            if (rangeCount == 0) return Value();
            return Value(ezarith::wrapRangeValue(
                rangeStart, rangeStep, rangeCount - 1));
        }
        return elements.empty() ? Value() : elements.back();
    }
    Value operator[](size_t i) const { 
        std::shared_lock<EZArrayMutex> lk(array_mutex);
        if (rangeBacked) {
            if (i >= rangeCount) return Value();
            return Value(ezarith::wrapRangeValue(rangeStart, rangeStep, i));
        }
        if (i >= elements.size()) return Value();
        return elements[i]; 
    }
    void set(size_t i, const Value& v) {
        std::unique_lock<EZArrayMutex> lk(array_mutex);
        materializeLocked();
        if (i < elements.size()) elements[i] = v;
    }
    void erase(size_t index) { 
        std::unique_lock<EZArrayMutex> lk(array_mutex);
        materializeLocked();
        if(index < elements.size()) elements.erase(elements.begin() + index); 
    }
    void insert(size_t index, const Value& v) { 
        std::unique_lock<EZArrayMutex> lk(array_mutex);
        materializeLocked();
        if(index <= elements.size()) elements.insert(elements.begin() + index, v); 
    }

    std::vector<Value> getElementsCopy() const {
        std::shared_lock<EZArrayMutex> lk(array_mutex);
        if (rangeBacked) {
            checkMaterializableLocked();
            std::vector<Value> copy;
            copy.reserve(rangeCount);
            for (size_t i = 0; i < rangeCount; ++i) {
                copy.emplace_back(
                    ezarith::wrapRangeValue(rangeStart, rangeStep, i));
            }
            return copy;
        }
        return elements;
    }
    
    template<typename Func>
    void modifyElements(Func&& func) {
        std::unique_lock<EZArrayMutex> lk(array_mutex);
        materializeLocked();
        func(elements);
    }

    bool isRange() const {
        std::shared_lock<EZArrayMutex> lk(array_mutex);
        return rangeBacked;
    }

};


#endif // EZARRAY_H
