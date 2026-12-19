// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ManagedProcesses.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <thread>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
using namespace pipelang::native_app_v19;

void check(bool condition, const char* step)
{
    if (!condition)
        throw std::runtime_error(step);
}

int worker(int argc, char** argv)
{
    if (std::string_view(argv[1]) == "capture") {
        if (argc != 4 || std::string_view(argv[2]) != "hello \"quoted\"\\" || *argv[3])
            return 3;
        std::fputs("abcdef", stdout);
        std::fputs("error", stderr);
        return 7;
    }
    if (std::string_view(argv[1]) == "wait") {
        const auto* value = std::getenv("READY");
        if (value && !std::getenv("INHERIT_TEST")) {
            std::puts(value);
            std::fflush(stdout);
        }
        std::this_thread::sleep_for(std::chrono::seconds(5));
    }
    return 0;
}

void exercise(const std::string& path, const std::string& directory)
{
    constexpr std::array<std::string_view, 3> print{"capture", "hello \"quoted\"\\", ""};
    const auto run = runProcess(path, print, directory, 2500, 3, 10, {});
    check(run.outcome == ProcessOutcome::Exited && run.exitCode == 7 && !run.cleanupError, "exit status");
    check(run.standardOutput.truncated && run.standardOutput.bytes == "abc", "bounded stdout");
    check(run.standardError.bytes == "error", "stderr");
    constexpr std::array<std::string_view, 1> wait{"wait"};
    const auto timeout = runProcess(path, wait, directory, 60, 0, 0, {});
    check(timeout.outcome == ProcessOutcome::TimedOut && !timeout.cleanupError, "timeout and cleanup");

    ManagedProcesses processes;
    constexpr std::array<std::string_view, 1> environment{"READY=started"};
    const auto child = processes.start(path, wait, directory, environment, 100, {});
    check(child.outcome == ManagedProcessOutcome::Started, "managed launch");
    const auto ready = processes.readReady(child.handle, 64, 2000, {});
    check(ready.outcome == ManagedProcessOutcome::Ready && ready.line == "started\r", "readiness");
    const auto stopped = processes.stop(child.handle, 0, 1000);
    check(stopped.outcome == ManagedProcessOutcome::Stopped && !stopped.cleanupError, "stop and reap");
    check(processes.stop(child.handle, 0, 500).outcome == ManagedProcessOutcome::InvalidRequest, "retired handle");

    const auto finished = processes.start(path, print, directory, {}, 100, {});
    const auto done = processes.readReady(finished.handle, 64, 2500, {});
    check(done.outcome == ManagedProcessOutcome::Exited && done.exitCode == 7, "worker exit");
    check(!processes.stop(finished.handle, 0, 1000).cleanupError, "completed worker cleanup");
}
}

int main(int argc, char** argv)
{
    if (argc > 1)
        return worker(argc, argv);
    try {
        exercise(std::filesystem::absolute(argv[0]).string(), std::filesystem::current_path().string());
        std::cout << "Windows process contract passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
