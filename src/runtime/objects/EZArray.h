#ifndef EZARRAY_H
#define EZARRAY_H

#include "runtime/Value.h"
#include "RecursiveTeardown.h"
#include <vector>
#include <string>
#include <unordered_map>
#include <memory>
#include <shared_mutex>
#include <mutex>
#include <cstdint>
#include <stdexcept>
#include <string>

struct EZArray {
    mutable std::shared_mutex array_mutex;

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
            const auto offset = static_cast<unsigned long long>(i) *
                                static_cast<unsigned long long>(rangeStep);
            materialized.emplace_back(static_cast<long long>(
                static_cast<unsigned long long>(rangeStart) + offset));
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
        std::shared_lock<std::shared_mutex> lk(array_mutex);
        if (rangeBacked) return;
        for (const Value& v : elements) visit(v);
    }

    size_t size() const { 
        std::shared_lock<std::shared_mutex> lk(array_mutex);
        return rangeBacked ? rangeCount : elements.size();
    }
    bool tryGet(size_t index, Value& value) const {
        std::shared_lock<std::shared_mutex> lk(array_mutex);
        if (rangeBacked) {
            if (index >= rangeCount) return false;
            const auto offset = static_cast<unsigned long long>(index) *
                                static_cast<unsigned long long>(rangeStep);
            value = Value(static_cast<long long>(
                static_cast<unsigned long long>(rangeStart) + offset));
            return true;
        }
        if (index >= elements.size()) return false;
        value = elements[index];
        return true;
    }
    bool empty() const { 
        std::shared_lock<std::shared_mutex> lk(array_mutex);
        return rangeBacked ? rangeCount == 0 : elements.empty();
    }
    void push_back(const Value& v) { 
        std::unique_lock<std::shared_mutex> lk(array_mutex);
        materializeLocked();
        elements.push_back(v); 
    }
    void pop_back() { 
        std::unique_lock<std::shared_mutex> lk(array_mutex);
        if (rangeBacked) {
            if (rangeCount > 0) --rangeCount;
            return;
        }
        materializeLocked();
        if(!elements.empty()) elements.pop_back(); 
    }
    void resize(size_t newSize) { 
        std::unique_lock<std::shared_mutex> lk(array_mutex);
        if (rangeBacked && newSize <= rangeCount) {
            rangeCount = newSize;
            return;
        }
        materializeLocked();
        elements.resize(newSize); 
    }
    Value back() const { 
        std::shared_lock<std::shared_mutex> lk(array_mutex);
        if (rangeBacked) {
            if (rangeCount == 0) return Value();
            const auto offset = static_cast<unsigned long long>(rangeCount - 1) *
                                static_cast<unsigned long long>(rangeStep);
            return Value(static_cast<long long>(
                static_cast<unsigned long long>(rangeStart) + offset));
        }
        return elements.empty() ? Value() : elements.back();
    }
    Value operator[](size_t i) const { 
        std::shared_lock<std::shared_mutex> lk(array_mutex);
        if (rangeBacked) {
            if (i >= rangeCount) return Value();
            const auto offset = static_cast<unsigned long long>(i) *
                                static_cast<unsigned long long>(rangeStep);
            return Value(static_cast<long long>(
                static_cast<unsigned long long>(rangeStart) + offset));
        }
        if (i >= elements.size()) return Value();
        return elements[i]; 
    }
    void set(size_t i, const Value& v) {
        std::unique_lock<std::shared_mutex> lk(array_mutex);
        materializeLocked();
        if (i < elements.size()) elements[i] = v;
    }
    void erase(size_t index) { 
        std::unique_lock<std::shared_mutex> lk(array_mutex);
        materializeLocked();
        if(index < elements.size()) elements.erase(elements.begin() + index); 
    }
    void insert(size_t index, const Value& v) { 
        std::unique_lock<std::shared_mutex> lk(array_mutex);
        materializeLocked();
        if(index <= elements.size()) elements.insert(elements.begin() + index, v); 
    }

    std::vector<Value> getElementsCopy() const {
        std::shared_lock<std::shared_mutex> lk(array_mutex);
        if (rangeBacked) {
            checkMaterializableLocked();
            std::vector<Value> copy;
            copy.reserve(rangeCount);
            for (size_t i = 0; i < rangeCount; ++i) {
                const auto offset = static_cast<unsigned long long>(i) *
                                    static_cast<unsigned long long>(rangeStep);
                copy.emplace_back(static_cast<long long>(
                    static_cast<unsigned long long>(rangeStart) + offset));
            }
            return copy;
        }
        return elements;
    }
    
    template<typename Func>
    void modifyElements(Func&& func) {
        std::unique_lock<std::shared_mutex> lk(array_mutex);
        materializeLocked();
        func(elements);
    }

    bool isRange() const {
        std::shared_lock<std::shared_mutex> lk(array_mutex);
        return rangeBacked;
    }

};


#endif // EZARRAY_H
