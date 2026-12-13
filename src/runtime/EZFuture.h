#ifndef EZFUTURE_H
#define EZFUTURE_H

// Windows-native future replacement for MinGW.
// std::promise/std::future cross-thread synchronization crashes when
// statically linking libstdc++ + libpthread on MinGW.
// This uses a Windows Event object on Windows, and std::condition_variable on non-Windows.

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <condition_variable>
#endif

#include <map>
#include <mutex>
#include <atomic>
#include <memory>
#include <functional>
#include <string>
#include <stdexcept>
#include <vector>

// Forward-declare Value to avoid circular includes. Full definition is in Value.h.
struct Value;

// Not copyable or movable — always use via pointer/shared_ptr
struct EZFuture {
#ifdef _WIN32
    HANDLE   hEvent;
#else
    std::condition_variable cv;
    bool     ready;
#endif
    mutable std::mutex mtx;
    Value*   result;  // heap-allocated copy of the result
    bool     hasError;
    std::string errorMsg;
    std::atomic<bool> cancellationRequested{false};
    bool     deferCancellationUntilWorkerExit = false;
    bool     cancellationPending = false;
    // Callbacks run when the future settles, in registration order. Keyed so a waiter
    // that lost a race (net_select) can unregister instead of piling up on a future
    // that stays pending.
    std::map<uint64_t, std::function<void()>> onReady;
    uint64_t nextCallbackId = 0;

    EZFuture()
#ifdef _WIN32
        // manual-reset, initially non-signaled
        : hEvent(CreateEvent(nullptr, 1, 0, nullptr))
        , result(nullptr)
        , hasError(false)
    {
        if (!hEvent) {
            throw std::runtime_error("CreateEvent failed for EZFuture");
        }
    }
#else
        : ready(false)
        , result(nullptr)
        , hasError(false)
    {}
#endif

    ~EZFuture();

    EZFuture(const EZFuture&)            = delete;
    EZFuture& operator=(const EZFuture&) = delete;

    // Store a result and signal the event.
    void set(const Value& val);

    void setError(const std::string& msg);
    void deferCancellationUntilTaskExit() {
        std::lock_guard<std::mutex> lock(mtx);
        deferCancellationUntilWorkerExit = true;
    }
    bool isError() const {
        std::lock_guard<std::mutex> lock(mtx);
        return hasError;
    }
    std::string getError() const {
        std::lock_guard<std::mutex> lock(mtx);
        return errorMsg;
    }

    // Request cancellation from an attached VM. Its future is completed only
    // after the VM has unwound; non-VM operations still become ready at once.
    void cancel() {
        std::map<uint64_t, std::function<void()>> callbacks;
        bool didCancel = false;
        bool deferCompletion = false;
        {
            std::lock_guard<std::mutex> lock(mtx);
            if (!result && !hasError && !cancellationPending) {
                cancellationPending = true;
                cancellationRequested.store(true, std::memory_order_release);
                deferCompletion = deferCancellationUntilWorkerExit;
                if (!deferCompletion) {
                    hasError = true;
                    errorMsg = "Cancelled";
#ifndef _WIN32
                    ready = true;
#endif
                    callbacks = std::move(onReady);
                    onReady.clear();
                }
                didCancel = true;
            }
        }
        if (!didCancel || deferCompletion) return;
#ifdef _WIN32
        SetEvent(hEvent);
#else
        cv.notify_all();
#endif
        for (auto& entry : callbacks) if (entry.second) entry.second();
    }

    // Cheap pre-check for the interpreter's per-instruction poll. An exchange()
    // is a locked read-modify-write (a full barrier), so doing it on every
    // bytecode made spawned tasks ~1.8x slower and bounced this cache line
    // between cores. A relaxed load is a plain read; only when it is set do we
    // pay for takeCancellationRequest().
    bool cancellationSignalled() const {
        return cancellationRequested.load(std::memory_order_relaxed);
    }

    bool takeCancellationRequest() {
        return cancellationRequested.exchange(false, std::memory_order_acq_rel);
    }

    // Block until ready, then return the stored result.
    Value get();

    // Block until ready.
    void wait() {
#ifdef _WIN32
        WaitForSingleObject(hEvent, INFINITE);
#else
        std::unique_lock<std::mutex> lock(mtx);
        cv.wait(lock, [this]{ return ready; });
#endif
    }

    // Non-blocking poll.
    bool isReady() const {
#ifdef _WIN32
        return WaitForSingleObject(hEvent, 0) == WAIT_OBJECT_0;
#else
        std::lock_guard<std::mutex> lock(mtx);
        return ready;
#endif
    }

    // Register a callback to be executed when the future is ready.
    void then(std::function<void()> callback) { thenWithToken(std::move(callback)); }

    // Like then(), and returns a token for cancelThen(). 0 means the callback already ran.
    uint64_t thenWithToken(std::function<void()> callback) {
        bool executeNow = false;
        uint64_t token = 0;
        {
            std::lock_guard<std::mutex> lock(mtx);
#ifdef _WIN32
            if (result || hasError) executeNow = true;
#else
            if (ready) executeNow = true;
#endif
            else {
                token = ++nextCallbackId;
                onReady.emplace(token, std::move(callback));
            }
        }
        if (executeNow) callback();
        return token;
    }

    // Drop a callback that has not run yet (no effect once the future settled).
    void cancelThen(uint64_t token) {
        if (token == 0) return;
        std::lock_guard<std::mutex> lock(mtx);
        onReady.erase(token);
    }
};

// Implementations are provided after Value is fully defined.
// Include this only AFTER including Value.h.
#ifdef EZFUTURE_IMPL
#include "runtime/Value.h"  // provides full Value definition

EZFuture::~EZFuture() {
#ifdef _WIN32
    if (hEvent) CloseHandle(hEvent);
#endif
    delete result;
}

void EZFuture::set(const Value& val) {
    std::map<uint64_t, std::function<void()>> callbacks;
    {
        std::lock_guard<std::mutex> lock(mtx);
        if (!result && !hasError) {
            result = new Value(val);
#ifndef _WIN32
            ready = true;
#endif
        }
        callbacks = std::move(onReady);
        onReady.clear();
    }
#ifdef _WIN32
    SetEvent(hEvent);
#else
    cv.notify_all();
#endif
    for (auto& entry : callbacks) if (entry.second) entry.second();
}

void EZFuture::setError(const std::string& msg) {
    std::map<uint64_t, std::function<void()>> callbacks;
    {
        std::lock_guard<std::mutex> lock(mtx);
        if (!result && !hasError) {
            hasError = true;
            errorMsg = cancellationPending ? "Cancelled" : msg;
#ifndef _WIN32
            ready = true;
#endif
        }
        callbacks = std::move(onReady);
        onReady.clear();
    }
#ifdef _WIN32
    SetEvent(hEvent);
#else
    cv.notify_all();
#endif
    for (auto& entry : callbacks) if (entry.second) entry.second();
}

Value EZFuture::get() {
    wait();
    std::lock_guard<std::mutex> lock(mtx);
    if (hasError) throw std::runtime_error(errorMsg);
    if (result) return *result;
    return Value();
}
#endif // EZFUTURE_IMPL

#endif // EZFUTURE_H

