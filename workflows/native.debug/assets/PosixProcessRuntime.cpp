// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ManagedProcesses.hpp"
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace pipelang::native_app_v19;

void check(bool condition, const char* step)
{
    if (!condition)
        throw std::runtime_error(step);
}

void exercise()
{
    constexpr std::array<std::string_view, 2> print{"-c", "printf abcdef; printf error >&2; exit 7"};
    const auto run = runProcess("/bin/sh", print, "/", 2000, 3, 10, {});
    check(run.outcome == ProcessOutcome::Exited && run.exitCode == 7, "exit status");
    check(run.standardOutput.truncated && run.standardOutput.bytes == "abc", "bounded stdout");
    check(run.standardError.bytes == "error", "stderr");
    constexpr std::array<std::string_view, 1> sleep{"5"};
    const auto timeout = runProcess("/bin/sleep", sleep, "/", 40, 0, 0, {});
    check(timeout.outcome == ProcessOutcome::TimedOut && !timeout.cleanupError, "timeout and cleanup");

    ManagedProcesses processes;
    constexpr std::array<std::string_view, 2> worker{"-c", "echo \"$READY\"; exec /bin/sleep 5"};
    constexpr std::array<std::string_view, 1> environment{"READY=started"};
    const auto child = processes.start("/bin/sh", worker, "/", environment, 100, {});
    check(child.outcome == ManagedProcessOutcome::Started, "managed launch");
    const auto ready = processes.readReady(child.handle, 64, 1500, {});
    check(ready.outcome == ManagedProcessOutcome::Ready && ready.line == "started", "readiness");
    const auto stopped = processes.stop(child.handle, 100, 500);
    if (stopped.cleanupError)
        std::cerr << "stop cleanup error " << stopped.cleanupError << '\n';
    check(stopped.outcome == ManagedProcessOutcome::Stopped && !stopped.cleanupError, "stop and reap");
    check(processes.stop(child.handle, 0, 500).outcome == ManagedProcessOutcome::InvalidRequest, "retired handle");

    const auto workerExit = processes.start("/bin/sh", print, "/", {}, 100, {});
    check(workerExit.outcome == ManagedProcessOutcome::Started, "short worker launch");
    const auto done = processes.readReady(workerExit.handle, 64, 2000, {});
    check(done.outcome == ManagedProcessOutcome::Exited && done.exitCode == 7, "completed worker");
    const auto cleanup = processes.stop(workerExit.handle, 50, 500);
    check(cleanup.outcome == ManagedProcessOutcome::Stopped && !cleanup.cleanupError, "completed worker cleanup");
}
}

int main()
{
    try {
        exercise();
        std::cout << "POSIX process contract passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
