// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <mutex>
#include <optional>
#include <span>
#include <sys/wait.h>
#include <thread>
#ifdef __APPLE__
#include <libproc.h>
#endif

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

struct ProcessKillErrors {
    int group;
    int child;

    int first() const noexcept { return child ? child : group; }
};

#ifdef __APPLE__
// Darwin can return EPERM for a group containing only its unreaped leader.
// Keep the PID reserved until the exit and group membership are both proven.
inline bool onlyExitedLeader(pid_t pid) noexcept
{
    siginfo_t observed{};
    if (::waitid(P_PID, static_cast<id_t>(pid), &observed, WEXITED | WNOHANG | WNOWAIT) != 0 ||
        observed.si_pid != pid)
        return false;

    std::array<pid_t, 2> members{};
    const auto count = ::proc_listpgrppids(pid, members.data(), sizeof(members));
    return count == 1 && members.front() == pid;
}
#endif

inline ProcessKillErrors killOwnedProcess(pid_t pid) noexcept
{
    const int groupResult = ::kill(-pid, SIGKILL);
    int groupError = groupResult < 0 && errno != ESRCH ? errno : 0;
#ifdef __APPLE__
    if (groupError == EPERM && onlyExitedLeader(pid))
        groupError = 0;
#endif
    // The direct child can leave its original group.
    const int childResult = ::kill(pid, SIGKILL);
    const int childError = childResult < 0 && errno != ESRCH ? errno : 0;
    return {groupError, childError};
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

    enum class Owner { Blocking, Managed };

    static constexpr std::size_t blockingSlots = 128;
    static constexpr std::size_t managedSlots = 32;

    std::optional<std::size_t> claim(Owner owner)
    {
        const std::lock_guard lock(mutex_);
        const auto slots = std::span(children_);
        const auto partition = owner == Owner::Blocking ?
            slots.first(blockingSlots) : slots.last(managedSlots);
        const auto free = std::ranges::find(partition, 0, &WaitSlot::pid);
        if (free == partition.end())
            return std::nullopt;

        free->pid = -1;
        const auto offset = owner == Owner::Blocking ? 0 : blockingSlots;
        return offset + static_cast<std::size_t>(free - partition.begin());
    }

    void release(std::size_t slot) noexcept
    {
        const std::lock_guard lock(mutex_);
        children_[slot] = {};
    }

    void defer(std::size_t slot, pid_t pid, bool terminationRefused) noexcept
    {
        {
            const std::lock_guard lock(mutex_);
            auto& child = children_[slot];
            child.pid = pid;
            if (terminationRefused && slot >= blockingSlots)
                child.terminationDeadline = Clock::now() + terminationRetryWindow;
        }
        ready_.notify_one();
    }

private:
    using Clock = std::chrono::steady_clock;
    static constexpr auto terminationRetryWindow = std::chrono::seconds(1);

    struct WaitSlot {
        // Zero means free, negative means held by an invocation, positive means deferred.
        pid_t pid = 0;
        std::optional<Clock::time_point> terminationDeadline;
    };

    NativeProcessReaper() : worker_([this](std::stop_token stop) { reap(stop); }) {}

    void reap(std::stop_token stop)
    {
        std::unique_lock lock(mutex_);
        while (ready_.wait(lock, stop, [this] {
            return std::ranges::any_of(children_, [](const WaitSlot& child) { return child.pid > 0; });
        })) {
            if (stop.stop_requested())
                return;

            for (auto& child : children_) {
                if (child.pid <= 0)
                    continue;
                if (child.terminationDeadline && Clock::now() < *child.terminationDeadline) {
                    // Preserve the leader's PID and the group identity until signalling succeeds.
                    siginfo_t status{};
                    if (::waitid(P_PID, static_cast<id_t>(child.pid), &status, WEXITED | WNOHANG | WNOWAIT) < 0) {
                        if (errno == ECHILD)
                            child = {};
                        continue;
                    }
                    if (killOwnedProcess(child.pid).first())
                        continue;
                }

                // Once the retry window ends, irrevocably retire group signalling
                // before releasing the leader's PID. This slot only waits now.
                child.terminationDeadline.reset();
                const auto wait = tryReapProcess(child.pid);
                if (wait.finished)
                    child = {};
            }
            ready_.wait_for(lock, stop, std::chrono::milliseconds(25), [] { return false; });
        }
    }

    std::mutex mutex_;
    std::condition_variable_any ready_;
    std::array<WaitSlot, blockingSlots + managedSlots> children_{};
    std::jthread worker_;
};

}
