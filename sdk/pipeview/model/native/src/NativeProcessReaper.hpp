// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <sys/wait.h>
#include <thread>

namespace pipelang::native_app_v19 {

struct ProcessWait {
    bool finished = false;
    int error = 0;
};

inline ProcessWait tryReapProcess(pid_t pid, int* status = nullptr) noexcept
{
    const auto waited = ::waitpid(pid, status, WNOHANG);
    if (waited == pid)
        return {true, 0};
    if (waited == 0 || errno == EINTR)
        return {};

    const int error = errno;
    return {error == ECHILD, error};
}

// Reserve recovery capacity before launch. A slot belongs either to the calling
// invocation or to this worker. Only the current owner can wait for the child.
class NativeProcessReaper {
public:
    static NativeProcessReaper& instance()
    {
        static NativeProcessReaper reaper;
        return reaper;
    }

    std::optional<std::size_t> claim()
    {
        const std::lock_guard lock(mutex_);
        const auto free = std::ranges::find(children_, 0);
        if (free == children_.end())
            return std::nullopt;

        *free = -1;
        return static_cast<std::size_t>(free - children_.begin());
    }

    void release(std::size_t slot) noexcept
    {
        const std::lock_guard lock(mutex_);
        children_[slot] = 0;
    }

    void defer(std::size_t slot, pid_t pid) noexcept
    {
        {
            const std::lock_guard lock(mutex_);
            children_[slot] = pid;
        }
        ready_.notify_one();
    }

private:
    NativeProcessReaper() : worker_([this](std::stop_token stop) { reap(stop); }) {}

    void reap(std::stop_token stop)
    {
        std::unique_lock lock(mutex_);
        while (ready_.wait(lock, stop, [this] {
            return std::ranges::any_of(children_, [](pid_t pid) { return pid > 0; });
        })) {
            if (stop.stop_requested())
                return;

            for (auto& pid : children_) {
                if (pid <= 0)
                    continue;
                const auto wait = tryReapProcess(pid);
                if (wait.finished)
                    pid = 0;
            }
            ready_.wait_for(lock, stop, std::chrono::milliseconds(25), [] { return false; });
        }
    }

    std::mutex mutex_;
    std::condition_variable_any ready_;
    // Zero means free, negative means held by an invocation, positive means deferred.
    std::array<pid_t, 128> children_{};
    std::jthread worker_;
};

}
