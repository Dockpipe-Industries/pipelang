// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ManagedProcesses.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <thread>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <windows.h>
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
    if (std::string_view(argv[1]) == "descendant") {
        // Let the launcher exit first. More than the capture pipe can hold
        // must pass through the background drainer before Stop is called.
        Sleep(150);
        const std::string block(8192, 'x');
        for (int i = 0; i < 32; ++i) {
            if (std::fwrite(block.data(), 1, block.size(), stdout) != block.size())
                return 4;
        }
        std::fflush(stdout);
        std::ofstream("drained").close();
        while (!std::filesystem::exists("finish"))
            Sleep(10);
        Sleep(200);
        std::fputs("graceful", stderr);
        return 0;
    }
    if (std::string_view(argv[1]) == "launcher") {
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION child{};
        const auto path = std::filesystem::absolute(argv[0]).wstring();
        std::wstring command = L"worker descendant";
        if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                            nullptr, nullptr, &startup, &child))
            return 5;
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        std::puts("ready");
        return 0;
    }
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

    constexpr std::array<std::string_view, 1> launcher{"launcher"};
    const auto group = processes.start(path, launcher, directory, {}, 100, {});
    check(group.outcome == ManagedProcessOutcome::Started, "launch group");
    const auto started = processes.readReady(group.handle, 64, 2500, {});
    check(started.outcome == ManagedProcessOutcome::Ready, "launcher ready");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!std::filesystem::exists("drained") && std::chrono::steady_clock::now() < deadline)
        Sleep(10);
    check(std::filesystem::exists("drained"), "descendant stdout drained after leader exit");
    std::ofstream("finish").close();
    const auto groupStop = processes.stop(group.handle, 2000, 1000);
    check(groupStop.outcome == ManagedProcessOutcome::Stopped && !groupStop.cleanupError, "stop job");
    check(groupStop.standardError.bytes == "graceful", "descendant stderr during grace");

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
