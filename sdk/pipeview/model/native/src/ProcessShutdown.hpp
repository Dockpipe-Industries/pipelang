// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/result.hpp>
#include <atomic>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <signal.h>
#endif

namespace pipelang::native_app_v19 {

// Process lifetime storage remains valid even for a handler already in flight
// during restoration. Only the watcher touches the cancellation source.
static_assert(std::atomic<bool>::is_always_lock_free);
inline std::atomic<bool> shutdownRequested{false};

#ifdef _WIN32
inline BOOL WINAPI requestShutdown(DWORD event) noexcept
{
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT)
        return FALSE;

    shutdownRequested.store(true, std::memory_order_relaxed);
    return TRUE;
}

class ConsoleShutdownHandler {
public:
    ConsoleShutdownHandler()
    {
        // A detached process receives no console events. Do not attach it to
        // another console or claim to handle service control messages.
        if (GetConsoleCP() == 0)
            return;

        if (!SetConsoleCtrlHandler(requestShutdown, TRUE))
            throw model::ExecutionFailure("unable to install console shutdown handler");
        installed_ = true;
    }

    ConsoleShutdownHandler(const ConsoleShutdownHandler&) = delete;
    ConsoleShutdownHandler& operator=(const ConsoleShutdownHandler&) = delete;

    ~ConsoleShutdownHandler()
    {
        if (installed_)
            SetConsoleCtrlHandler(requestShutdown, FALSE);
    }

private:
    bool installed_ = false;
};
#else

extern "C" inline void requestShutdown(int) noexcept
{
    shutdownRequested.store(true, std::memory_order_relaxed);
}

class ShutdownHandler {
public:
    explicit ShutdownHandler(int signalNumber) : signalNumber_(signalNumber)
    {
        struct sigaction action{};
        action.sa_handler = requestShutdown;
        action.sa_flags = SA_RESTART;
        sigemptyset(&action.sa_mask);
        if (sigaction(signalNumber_, &action, &previous_) != 0)
            throw model::ExecutionFailure("unable to install process shutdown handler");
    }

    ShutdownHandler(const ShutdownHandler&) = delete;
    ShutdownHandler& operator=(const ShutdownHandler&) = delete;

    ~ShutdownHandler()
    {
        sigaction(signalNumber_, &previous_, nullptr);
    }

private:
    int signalNumber_;
    struct sigaction previous_{};
};
#endif

}
