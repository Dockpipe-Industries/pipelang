// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/cancellation.hpp>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <poll.h>
#endif

namespace pipelang::native_app_v19 {

// The caller owns the descriptor. Observe readiness without consuming data.
// Join before releasing the cancellation source on every return path.
class BodyCancellationWatcher {
public:
    BodyCancellationWatcher(const model::CancellationSource& body,
        std::optional<int> descriptor,
        std::chrono::milliseconds delay)
        : worker_([this, &body, descriptor, delay] {
            if (descriptor) {
                if (waitForInput(*descriptor))
                    body.cancel();
                return;
            }

            std::unique_lock lock(mutex_);
            if (condition_.wait_for(lock, delay, [this] { return stopped_; }))
                return;
            lock.unlock();
            body.cancel();
        })
    {
    }

    ~BodyCancellationWatcher()
    {
        {
            std::lock_guard lock(mutex_);
            stopped_ = true;
        }
        condition_.notify_one();
        worker_.join();
    }

    BodyCancellationWatcher(const BodyCancellationWatcher&) = delete;
    BodyCancellationWatcher& operator=(const BodyCancellationWatcher&) = delete;

private:
    bool waitForInput(int descriptor)
    {
#ifdef _WIN32
        // Windows accepts only the inherited standard input pipe.
        if (descriptor != 0)
            return false;
        const auto pipe = GetStdHandle(STD_INPUT_HANDLE);
#else
        pollfd trigger{descriptor, POLLIN, 0};
#endif
        std::unique_lock lock(mutex_);
        while (!stopped_) {
#ifdef _WIN32
            DWORD available = 0;
            if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr))
                return false;
            if (available != 0)
                return true;
            condition_.wait_for(lock, std::chrono::milliseconds(20), [this] { return stopped_; });
#else
            lock.unlock();
            const int ready = ::poll(&trigger, 1, 20);
            const bool interrupted = ready < 0 && errno == EINTR;
            lock.lock();
            if (ready == 0 || interrupted)
                continue;
            return !stopped_ && ready > 0 && (trigger.revents & POLLIN) != 0;
#endif
        }
        return false;
    }

    std::mutex mutex_;
    std::condition_variable condition_;
    bool stopped_ = false;
    std::thread worker_;
};

}
