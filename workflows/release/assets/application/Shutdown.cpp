// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// The native fixture owns a private console on Windows. Never signal the
// workflow's console, supervisor or an unrelated process group.
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include "../../../../src/native/support/WindowsProcessPlatform.hpp"
#else
#include <arpa/inet.h>
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "../../../../sdk/pipeview/model/native/src/ProcessShutdown.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

void check(bool condition, const std::string& message)
{
    if (!condition)
        throw std::runtime_error(message);
}

std::string readBytes(const std::string& path)
{
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

// Run in the fixture's private console or signal context. The observer is
// registered before the launcher and must become active again on unwinding.
std::atomic<bool> restored{false};

#ifdef _WIN32
BOOL WINAPI handleEvent(DWORD event)
{
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT)
        return FALSE;

    restored.store(true, std::memory_order_relaxed);
    return TRUE;
}
#else
extern "C" void observeRestoration(int)
{
    restored.store(true, std::memory_order_relaxed);
}
#endif

struct StartupFailure {};

void checkRestoration(bool interrupt)
{
    using namespace pipelang::native_app_v19;
    restored.store(false, std::memory_order_relaxed);
    shutdownRequested.store(false, std::memory_order_relaxed);
#ifdef _WIN32
    const auto event = interrupt ? CTRL_C_EVENT : CTRL_BREAK_EVENT;
    const auto notify = [event] {
        check(GenerateConsoleCtrlEvent(event, 0), "cannot test console handler restoration");
    };
#else
    const auto signal = interrupt ? SIGINT : SIGTERM;
    struct sigaction observer{};
    struct sigaction previous{};
    observer.sa_handler = observeRestoration;
    sigemptyset(&observer.sa_mask);
    check(sigaction(signal, &observer, &previous) == 0, "cannot install signal observer");
    const auto notify = [signal] {
        check(raise(signal) == 0, "cannot test signal handler restoration");
    };
#endif
    const auto waitForEvent = [](const std::atomic<bool>& flag) {
        const auto deadline = Clock::now() + 5s;
        while (!flag.load(std::memory_order_relaxed)) {
            check(Clock::now() < deadline, "unexpected shutdown handler after registration or restoration");
            std::this_thread::sleep_for(5ms);
        }
    };
    try {
#ifdef _WIN32
        ConsoleShutdownHandler handler;
#else
        ShutdownHandler handler(signal);
#endif
        notify();
        waitForEvent(shutdownRequested);
        check(!restored.load(std::memory_order_relaxed), "shutdown leaked to previous handler");
        throw StartupFailure{};
    } catch (const StartupFailure&) {
        // Exercise the same scoped cleanup as an argument conversion failure.
    }

    shutdownRequested.store(false, std::memory_order_relaxed);
    notify();
    waitForEvent(restored);
    check(!shutdownRequested.load(std::memory_order_relaxed), "launcher retained shutdown handler");
#ifndef _WIN32
    check(sigaction(signal, &previous, nullptr) == 0, "cannot restore test signal disposition");
#endif
}

#ifdef _WIN32
using pipelang::windows_process::Handle;
using pipelang::windows_process::wide;

void privateConsole()
{
    FreeConsole();
    check(AllocConsole() && SetConsoleCtrlHandler(nullptr, FALSE) &&
        SetConsoleCtrlHandler(handleEvent, TRUE), "cannot isolate console");
    WSADATA data{};
    check(WSAStartup(MAKEWORD(2, 2), &data) == 0, "cannot initialize Winsock");
}
#endif

class Child {
public:
    Child(const std::string& name, const std::vector<std::string>& arguments)
        : output_(name + ".out"), diagnostic_(name + ".err")
    {
#ifdef _WIN32
        SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        const auto open = [&](const std::string& path) {
            return CreateFileW(wide(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                &inheritable, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        };
        Handle output(open(output_));
        Handle error(open(diagnostic_));
        Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
            &inheritable, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = output.get();
        startup.hStdError = error.get();
        startup.hStdInput = input.get();
        std::wstring command;
        for (const auto& argument : arguments) {
            if (!command.empty())
                command += L' ';
            command += pipelang::windows_process::quoted(argument);
        }
        PROCESS_INFORMATION child{};
        check(CreateProcessW(wide(arguments.front()).c_str(), command.data(), nullptr, nullptr,
            TRUE, 0, nullptr, nullptr, &startup, &child), "cannot start console application");
        CloseHandle(child.hThread);
        *process_.address() = child.hProcess;
#else
        pid_ = fork();
        check(pid_ >= 0, "cannot fork application");
        if (pid_ == 0) {
            if (!freopen(output_.c_str(), "wb", stdout) || !freopen(diagnostic_.c_str(), "wb", stderr))
                _exit(125);
            std::vector<char*> command;
            for (const auto& argument : arguments)
                command.push_back(const_cast<char*>(argument.c_str()));
            command.push_back(nullptr);
            execv(command.front(), command.data());
            _exit(126);
        }
#endif
    }

    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;

    ~Child()
    {
        if (finished_)
            return;
#ifdef _WIN32
        TerminateProcess(process_.get(), 125);
        WaitForSingleObject(process_.get(), 5000);
#else
        kill(pid_, SIGKILL);
        waitpid(pid_, nullptr, 0);
#endif
    }

    std::string waitFor(const std::string& suffix)
    {
        const auto deadline = Clock::now() + 5s;
        while (Clock::now() < deadline) {
            const auto events = readBytes(output_);
            if (events.ends_with(suffix))
                return events;
            std::this_thread::sleep_for(10ms);
        }
        throw std::runtime_error("listener startup failed: " + readBytes(diagnostic_));
    }

    void notify(bool interrupt)
    {
#ifdef _WIN32
        check(GenerateConsoleCtrlEvent(interrupt ? CTRL_C_EVENT : CTRL_BREAK_EVENT, 0),
            "console event failed");
#else
        check(kill(pid_, interrupt ? SIGINT : SIGTERM) == 0, "signal failed");
#endif
    }

    void expect(int expected, const std::string& output, const std::string& error)
    {
#ifdef _WIN32
        DWORD status = 0;
        check(WaitForSingleObject(process_.get(), 5000) == WAIT_OBJECT_0 &&
            GetExitCodeProcess(process_.get(), &status), "application exit timeout");
        const int code = static_cast<int>(status);
#else
        const auto deadline = Clock::now() + 5s;
        int status = 0;
        pid_t waited = 0;
        while ((waited = waitpid(pid_, &status, WNOHANG)) == 0) {
            check(Clock::now() < deadline, "application exit timeout");
            std::this_thread::sleep_for(10ms);
        }
        check(waited == pid_, "cannot wait for application");
        const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
        finished_ = true;
        check(code == expected && readBytes(output_) == output && readBytes(diagnostic_) == error,
            "unexpected application exit " + std::to_string(code) + ": " +
            readBytes(output_) + readBytes(diagnostic_));
    }

private:
    std::string output_;
    std::string diagnostic_;
    bool finished_ = false;
#ifdef _WIN32
    Handle process_;
#else
    pid_t pid_ = -1;
#endif
};

void exercise(const std::string& app, bool interrupt)
{
    // Give each event its own log. A previous run's final line can be
    // visible to the parent before a forked child redirects its output.
    const std::string prefix = interrupt ? "interrupt-" : "terminate-";
    Child listener(prefix + "listener", {app, "--port", "0"});
    const auto ready = listener.waitFor("\n");
    const auto port = ready.substr(0, ready.size() - 1);
    check(!port.empty() && port.size() <= 5 && port.find_first_not_of("0123456789") == std::string::npos &&
        std::stoi(port) > 0 && std::stoi(port) <= 65535, "invalid listener port");
    Child duplicate(prefix + "duplicate", {app, "--port", port});
    duplicate.expect(1, "", "cannot listen\n");
    listener.notify(interrupt);
    listener.expect(0, ready + "closed\n", "");

    Child reader(prefix + "reader", {app, "--port", port});
    check(reader.waitFor("\n") == ready, "listener port changed");
    const auto peer = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in endpoint{};
    endpoint.sin_family = AF_INET;
    endpoint.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    endpoint.sin_port = htons(static_cast<unsigned short>(std::stoi(port)));
    check(connect(peer, reinterpret_cast<sockaddr*>(&endpoint), sizeof(endpoint)) == 0, "connect failed");
    reader.waitFor("reading\n");
    std::this_thread::sleep_for(50ms);
    reader.notify(interrupt);
    reader.notify(interrupt);
    reader.expect(0, ready + "reading\nclosed\n", "");
#ifdef _WIN32
    closesocket(peer);
#else
    close(peer);
#endif

    Child reused(prefix + "reused", {app, "--port", port});
    check(reused.waitFor("\n") == ready, "port reuse failed");
    reused.notify(interrupt);
    reused.expect(0, ready + "closed\n", "");
}
}

int main(int argc, char** argv)
{
    try {
        if (argc == 4 && std::string(argv[1]) == "--crypto") {
#ifdef _WIN32
            privateConsole();
#endif
            Child streams("streams", {argv[2], argv[3]});
            const auto deadline = Clock::now() + 5s;
            while (readBytes(argv[3]) != "ready") {
                check(Clock::now() < deadline, "crypto startup failed: " + readBytes("streams.err"));
                std::this_thread::sleep_for(10ms);
            }
            streams.notify(false);
            streams.expect(0, "", "");
            return 0;
        }

        check(argc == 3, "expected service and argument probe");
#ifdef _WIN32
        privateConsole();
#endif
        checkRestoration(true);
        checkRestoration(false);
        Child arguments("argv", {argv[2], "", "café 雪", "a \"quote\" here", "--cancel"});
        arguments.expect(0, "", "");
        exercise(argv[1], true);
        exercise(argv[1], false);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
