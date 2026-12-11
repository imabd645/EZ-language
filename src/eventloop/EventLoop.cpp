#include "eventloop/EventLoop.h"
#include <chrono>
#include <iostream>
#include <thread>
#include "runtime/Environment.h"
#define EZFUTURE_IMPL
#include "runtime/EZFuture.h"

EventLoop::EventLoop() : ownerThread(std::this_thread::get_id()) {
    uv_async_init(uv_default_loop(), &asyncTaskHandle, asyncCallback);
    asyncTaskHandle.data = this;
    // Deliberately keep asyncTaskHandle ref'd so uv_run() blocks until we call uv_stop()
}

void EventLoop::asyncCallback(uv_async_t* handle) {
    EventLoop* loop = static_cast<EventLoop*>(handle->data);
    
    std::function<void()> task;
    while (true) {
        {
            std::lock_guard<std::mutex> lock(loop->queueMutex);
            if (loop->taskQueue.empty()) break;
            task = std::move(loop->taskQueue.front());
            loop->taskQueue.pop();
        }
        
        if (task) {
            try {
                task();
            } catch (const RuntimeError& e) {
                std::cerr << "[EventLoop] Uncaught RuntimeError: " << e.what() << std::endl;
            } catch (const std::exception& e) {
                std::cerr << "[EventLoop] Uncaught std::exception: " << e.what() << std::endl;
            } catch (...) {
                std::cerr << "[EventLoop] Uncaught unknown exception" << std::endl;
            }
        }
    }

    // After processing tasks, evaluate if we should stop the libuv loop
    // One snapshot under the lock -- see the matching comment in run().
    bool hasTasks = false;
    bool idle = false;
    {
        std::lock_guard<std::mutex> lock(loop->queueMutex);
        hasTasks = !loop->taskQueue.empty();
        idle = (loop->pendingIoCount == 0);
    }

    if (!hasTasks && idle) {
        uv_stop(uv_default_loop());
    }
}

void EventLoop::pushTask(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        taskQueue.push(std::move(task));
    }
    uv_async_send(&asyncTaskHandle);
}

void EventLoop::retain() {
    std::lock_guard<std::mutex> lock(queueMutex);
    pendingIoCount++;
}

void EventLoop::release() {
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        pendingIoCount--;
        if (pendingIoCount < 0) {
            std::cerr << "[EventLoop] WARNING: pendingIoCount underflow (double release detected)." << std::endl;
            pendingIoCount = 0;
        }
    }
    // Wake up the loop to evaluate the exit condition
    uv_async_send(&asyncTaskHandle);
}

void EventLoop::run() {
    if (isRunning.exchange(true)) {
        throw std::runtime_error("EventLoop is already running on another thread or re-entrantly.");
    }

    struct RunGuard {
        std::atomic<bool>& flag;
        ~RunGuard() { flag = false; }
    } guard{isRunning};

    while (!stopRequested) {
        asyncCallback(&asyncTaskHandle);
        // Decide whether to exit from ONE consistent snapshot. pendingIoCount is
        // guarded by queueMutex, and a worker does pushTask() and then release():
        // reading the counter outside the lock (and after a separate queue check)
        // could see "queue empty" from before the push and "count == 0" from
        // after the release, and exit with that task still queued -- dropping
        // the continuation of an awaited spawn().
        bool hasTasks = false;
        bool idle = false;
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            hasTasks = !taskQueue.empty();
            idle = (pendingIoCount == 0);
        }

        if (!hasTasks && idle) {
            break;
        }

        uv_run(uv_default_loop(), UV_RUN_DEFAULT);
    }
}

void EventLoop::pumpOnce() {
    asyncCallback(&asyncTaskHandle);
    uv_run(uv_default_loop(), UV_RUN_NOWAIT);
    std::this_thread::sleep_for(std::chrono::microseconds(200)); // do not spin a core
}

void EventLoop::stop() {
    stopRequested = true;
    uv_stop(uv_default_loop());
}
