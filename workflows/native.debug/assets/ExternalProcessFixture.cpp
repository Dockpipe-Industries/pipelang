// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ManagedProcesses.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
std::atomic<bool> denyProcessSignals = false;
std::atomic<unsigned> deniedKillAttempts = 0;
bool delayTermination = false;
bool denyGracefulTermination = false;
std::atomic<pid_t> holdChildWait = 0;
std::chrono::steady_clock::time_point terminationSent;
}

extern "C" int __real_kill(pid_t pid, int signal);
extern "C" pid_t __real_waitpid(pid_t pid, int* status, int options);

extern "C" pid_t __wrap_waitpid(pid_t pid, int* status, int options)
{
    if ((options & WNOHANG) && pid == holdChildWait)
        return 0;
    return __real_waitpid(pid, status, options);
}

extern "C" int __wrap_kill(pid_t pid, int signal)
{
    if (signal == SIGKILL && denyProcessSignals) {
        ++deniedKillAttempts;
        errno = EPERM;
        return -1;
    }
    if (signal == SIGTERM && denyGracefulTermination) {
        errno = EPERM;
        return -1;
    }
    if (signal == SIGTERM && delayTermination) {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        const int result = __real_kill(pid, signal);
        terminationSent = std::chrono::steady_clock::now();
        return result;
    }
    return __real_kill(pid, signal);
}

namespace {

using namespace std::chrono_literals;
namespace fs = std::filesystem;
using pipelang::model::CancellationSource;
using pipelang::native_app_v19::ManagedProcessOutcome;
using pipelang::native_app_v19::ManagedProcesses;
using pipelang::native_app_v19::ProcessOutcome;
using pipelang::native_app_v19::runProcess;

void check(bool condition, std::string_view problem)
{
    if (!condition)
        throw std::runtime_error(std::string(problem));
}

void writeAll(int descriptor, std::string_view bytes)
{
    while (!bytes.empty()) {
        const auto count = ::write(descriptor, bytes.data(), bytes.size());
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            std::exit(2);
        bytes.remove_prefix(static_cast<std::size_t>(count));
    }
}

int childMain(std::span<char*> arguments)
{
    const std::string_view mode = arguments.front();
    if (mode == "literal") {
        check(arguments.size() == 4 && arguments[1][0] == '\0' && std::string_view(arguments[2]) == "two words" &&
              std::string_view(arguments[3]) == ";$(false)*'&|", "shell text or empty argument changed");
        const char* cwd = std::getenv("PIPELANG_EXPECTED_CWD");
        check(cwd && fs::current_path() == cwd, "working directory or inherited environment changed");
        char input;
        check(::read(STDIN_FILENO, &input, 1) == 0, "stdin should be at EOF");
        writeAll(STDOUT_FILENO, "literal-out");
        writeAll(STDERR_FILENO, "literal-err");
        return 127;
    }
    if (mode == "descriptors") {
        check(::fcntl(90, F_GETFD) < 0 && errno == EBADF, "an unrelated parent descriptor was inherited");
        return 0;
    }
    if (mode == "signal") {
        ::raise(SIGTERM);
        return 2;
    }
    if (mode == "ready-then-exit") {
        writeAll(STDOUT_FILENO, "ready\n");
        std::ofstream marker("readiness-pid");
        marker << ::getpid() << '\n';
        marker.close();
        check(static_cast<bool>(marker), "could not write readiness PID");
        return 17;
    }
    if (mode == "signal-denied" || mode == "managed-signal-denied") {
        writeAll(STDOUT_FILENO, std::to_string(::getpid()));
        if (mode == "managed-signal-denied")
            writeAll(STDOUT_FILENO, "\n");
        const auto deadline = std::chrono::steady_clock::now() + 4s;
        while (!fs::exists("release-child") && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(5ms);
        return 0;
    }
    if (mode == "stubborn-group") {
        check(::signal(SIGTERM, SIG_IGN) != SIG_ERR, "could not ignore SIGTERM");
        const auto descendant = ::fork();
        check(descendant >= 0, "could not fork the stubborn descendant");
        if (descendant == 0) {
            std::this_thread::sleep_for(8s);
            ::_exit(0);
        }
        writeAll(STDOUT_FILENO, std::to_string(::getpid()) + " " + std::to_string(descendant) + "\n");
        std::this_thread::sleep_for(8s);
        return 0;
    }
    if (mode == "descendant") {
        const auto pid = ::fork();
        check(pid >= 0, "could not fork fixture descendant");
        if (pid == 0) {
            ::sleep(4);
            ::_exit(0);
        }
        writeAll(STDOUT_FILENO, "parent-exited");
        return 0;
    }
    const std::string output(4096, 'o');
    const std::string diagnostic(4096, 'e');
    if (mode == "cancel") {
        writeAll(STDOUT_FILENO, output);
        writeAll(STDERR_FILENO, diagnostic);
        const int marker = ::open("writing", O_CREAT | O_WRONLY | O_CLOEXEC | O_EXCL, 0600);
        check(marker >= 0, "could not create cancellation marker");
        ::close(marker);
    }
    for (int iteration = 0; iteration < 512; ++iteration) {
        writeAll(STDOUT_FILENO, output);
        writeAll(STDERR_FILENO, diagnostic);
        if (mode == "cancel")
            std::this_thread::sleep_for(5ms);
    }
    if (mode == "timeout")
        std::this_thread::sleep_for(4s);
    return 0;
}

std::size_t openDescriptors()
{
    return static_cast<std::size_t>(std::distance(fs::directory_iterator("/proc/self/fd"), fs::directory_iterator{}));
}

void noChild()
{
    check(::waitpid(-1, nullptr, WNOHANG) < 0 && errno == ECHILD, "owned child was left running or waitable");
}

void checkPartialLaunch(std::string_view executable, std::string_view cwd)
{
    rlimit original{};
    check(::getrlimit(RLIMIT_NOFILE, &original) == 0, "could not read descriptor limit");
    auto limited = original;
    limited.rlim_cur = std::min<rlim_t>(64, original.rlim_cur);
    check(::setrlimit(RLIMIT_NOFILE, &limited) == 0, "could not apply fixture descriptor limit");

    std::vector<int> fillers;
    while (true) {
        const int fd = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            break;
        fillers.push_back(fd);
    }
    check(errno == EMFILE && fillers.size() >= 2, "could not fill the fixture descriptor table");
    for (int count = 0; count < 2; ++count) {
        ::close(fillers.back());
        fillers.pop_back();
    }
    const auto result = runProcess(executable, {}, cwd, 500, 10, 10, {});
    for (const int fd : fillers)
        ::close(fd);
    check(::setrlimit(RLIMIT_NOFILE, &original) == 0, "could not restore descriptor limit");
    check(result.outcome == ProcessOutcome::LaunchFailed && result.systemError == EMFILE,
          "partial pipe setup did not report launch failure");
    noChild();
}

void checkDeniedSignal(std::string_view executable, const fs::path& cwd)
{
    const auto release = cwd / "release-child";
    denyProcessSignals = true;
    const auto result = runProcess(executable, std::array<std::string_view, 1>{"signal-denied"},
                                   cwd.string(), 500, 32, 32, {});
    denyProcessSignals = false;
    check(result.outcome == ProcessOutcome::TimedOut && result.cleanupError == EPERM,
          "a refused SIGKILL did not preserve timeout and report EPERM");

    const auto pid = static_cast<pid_t>(std::stoi(result.standardOutput.bytes));
    check(::kill(pid, 0) == 0, "timeout did not return while the child was still running");
    const int marker = ::open(release.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC | O_EXCL, 0600);
    check(marker >= 0, "could not release the deferred child");
    ::close(marker);

    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (::kill(pid, 0) == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(5ms);
    check(::kill(pid, 0) < 0 && errno == ESRCH, "deferred child did not exit and get reaped");
    noChild();
    fs::remove(release);
}

void waitForManagedReaper(pid_t pid)
{
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (::kill(pid, 0) == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(5ms);
    check(::kill(pid, 0) < 0 && errno == ESRCH, "managed deferred child was not reaped");
    noChild();
}

void checkQueuedReadinessAfterExit(std::string_view executable, const std::string& cwd)
{
    ManagedProcesses owner;
    const std::array<std::string_view, 1> arguments{"ready-then-exit"};
    const auto started = owner.start(executable, arguments, cwd, {}, 32, {});
    check(started.outcome == ManagedProcessOutcome::Started, "ready-then-exit child did not start");

    const auto marker = fs::path(cwd) / "readiness-pid";
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    siginfo_t status{};
    while (std::chrono::steady_clock::now() < deadline) {
        std::ifstream input(marker);
        pid_t pid = 0;
        if (input >> pid && pid > 0) {
            const int observed = ::waitid(P_PID, static_cast<id_t>(pid), &status, WEXITED | WNOHANG | WNOWAIT);
            check(observed == 0 || errno == EINTR, "could not observe readiness fixture exit");
            if (observed == 0 && status.si_pid == pid)
                break;
        }
        std::this_thread::sleep_for(5ms);
    }

    check(status.si_pid > 0 && status.si_code == CLD_EXITED && status.si_status == 17,
          "child did not exit before its readiness was read");
    const auto ready = owner.readReady(started.handle, 6, 1000, {});
    check(ready.outcome == ManagedProcessOutcome::Ready && ready.line == "ready",
          "exit discarded the complete queued readiness line");
    const auto stopped = owner.stop(started.handle, 0, 500);
    check(stopped.outcome == ManagedProcessOutcome::Stopped && stopped.cleanupError == 0 &&
          stopped.exitCode == 17, "cleanup did not retain the child's exit code");
    noChild();
    fs::remove(marker);
}

void checkManagedOwnership(std::string_view executable, const std::string& cwd)
{
    const std::array<std::string_view, 1> arguments{"cancel"};
    const auto marker = fs::path(cwd) / "writing";
    ManagedProcesses owner;
    ManagedProcesses other;
    const auto invalid = owner.start(executable, arguments, cwd,
        std::array<std::string_view, 2>{"DUPLICATE=one", "DUPLICATE=two"}, 32, {});
    check(invalid.outcome == ManagedProcessOutcome::InvalidRequest, "duplicate environment name accepted");
    const auto started = owner.start(executable, arguments, cwd, {}, 32, {});
    check(started.outcome == ManagedProcessOutcome::Started, "managed cancellation process failed to start");
    check(other.stop(started.handle, 0, 500).outcome == ManagedProcessOutcome::InvalidRequest,
          "foreign owner could stop a managed child");

    CancellationSource source;
    bool sawOutput = false;
    std::jthread canceller([&] {
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!fs::exists(marker) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(5ms);
        sawOutput = fs::exists(marker);
        source.cancel();
    });

    const auto ready = owner.readReady(started.handle, 1024 * 1024, 4000, source.token());
    canceller.join();
    check(sawOutput && ready.outcome == ManagedProcessOutcome::Cancelled &&
          ready.standardError.bytes == std::string(32, 'e') && ready.standardError.truncated,
          "managed live cancellation did not retain bounded stderr");
    delayTermination = true;
    const auto stopped = owner.stop(started.handle, 100, 500);
    const auto postSignalGrace = std::chrono::steady_clock::now() - terminationSent;
    delayTermination = false;
    check(stopped.outcome == ManagedProcessOutcome::Stopped && stopped.cleanupError == 0 &&
          stopped.signal == SIGTERM && postSignalGrace >= 100ms && postSignalGrace < 2s,
          "managed graceful stop exceeded or skipped its post-SIGTERM window");
    check(owner.stop(started.handle, 0, 500).outcome == ManagedProcessOutcome::InvalidRequest,
          "stale managed handle was accepted");
    noChild();
    fs::remove(marker);

    const std::array<std::string_view, 1> deniedArguments{"managed-signal-denied"};
    const auto denied = owner.start(executable, deniedArguments, cwd, {}, 32, {});
    check(denied.outcome == ManagedProcessOutcome::Started, "managed cleanup failure fixture failed to start");
    const auto readiness = owner.readReady(denied.handle, 4096, 2000, {});
    check(readiness.outcome == ManagedProcessOutcome::Ready, "managed cleanup failure fixture did not report its PID");
    const auto pid = static_cast<pid_t>(std::stoi(readiness.line));
    denyProcessSignals = true;
    const auto failedCleanup = owner.stop(denied.handle, 0, 500);
    denyProcessSignals = false;
    check(failedCleanup.outcome == ManagedProcessOutcome::Failed && failedCleanup.cleanupError == EPERM &&
          failedCleanup.handle == denied.handle && ::kill(pid, 0) == 0,
          "refused termination did not preserve the live managed handle");
    const auto retried = owner.stop(denied.handle, 0, 500);
    check(retried.outcome == ManagedProcessOutcome::Stopped && retried.cleanupError == 0 &&
          retried.signal == SIGKILL && ::kill(pid, 0) < 0 && errno == ESRCH,
          "retry did not terminate and reap the same managed child");
    noChild();

    pid_t abandonedPid = 0;
    {
        ManagedProcesses abandoned;
        const auto running = abandoned.start(executable, deniedArguments, cwd, {}, 32, {});
        const auto output = abandoned.readReady(running.handle, 4096, 2000, {});
        check(output.outcome == ManagedProcessOutcome::Ready, "abandoned child did not report readiness");
        abandonedPid = static_cast<pid_t>(std::stoi(output.line));
        denyProcessSignals = true;
        const auto refused = abandoned.stop(running.handle, 0, 500);
        check(refused.outcome == ManagedProcessOutcome::Failed && refused.cleanupError == EPERM,
              "failed Stop did not leave cleanup to the frame owner");
    }
    const unsigned attemptsAfterTeardown = deniedKillAttempts;
    const auto retryDeadline = std::chrono::steady_clock::now() + 2s;
    while (deniedKillAttempts == attemptsAfterTeardown && std::chrono::steady_clock::now() < retryDeadline)
        std::this_thread::sleep_for(5ms);
    const bool retriedInBackground = deniedKillAttempts > attemptsAfterTeardown && ::kill(abandonedPid, 0) == 0;
    denyProcessSignals = false;
    check(retriedInBackground, "the worker did not retry termination after frame teardown");
    waitForManagedReaper(abandonedPid);
}

void checkDeferredManagedCleanup(std::string_view executable, const std::string& cwd)
{
    const std::array<std::string_view, 1> arguments{"managed-signal-denied"};
    ManagedProcesses owner;
    const auto launched = owner.start(executable, arguments, cwd, {}, 32, {});
    const auto readiness = owner.readReady(launched.handle, 4096, 2000, {});
    check(readiness.outcome == ManagedProcessOutcome::Ready, "deferred reap fixture did not report its PID");
    const auto pid = static_cast<pid_t>(std::stoi(readiness.line));
    holdChildWait = pid;
    denyGracefulTermination = true;
    const auto result = owner.stop(launched.handle, 10, 10);
    denyGracefulTermination = false;
    check(result.outcome == ManagedProcessOutcome::ReapDeferred && result.cleanupError == EPERM,
          "an earlier signal failure obscured the deferred reap");
    check(owner.stop(launched.handle, 0, 500).outcome == ManagedProcessOutcome::InvalidRequest,
          "a handle remained callable after its wait was handed off");
    holdChildWait = 0;
    waitForManagedReaper(pid);

    pid_t naturallyExitingPid = 0;
    {
        ManagedProcesses abandoned;
        const auto child = abandoned.start(executable, arguments, cwd, {}, 32, {});
        const auto ready = abandoned.readReady(child.handle, 4096, 2000, {});
        check(ready.outcome == ManagedProcessOutcome::Ready, "refused teardown fixture did not report its PID");
        naturallyExitingPid = static_cast<pid_t>(std::stoi(ready.line));
        denyProcessSignals = true;
    }

    const auto release = fs::path(cwd) / "release-child";
    const int descriptor = ::open(release.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC | O_EXCL, 0600);
    check(descriptor >= 0, "could not release the child while signals were still denied");
    ::close(descriptor);
    waitForManagedReaper(naturallyExitingPid);
    denyProcessSignals = false;
    fs::remove(release);
}

pid_t waitForGroupMember(pid_t pid, int& status)
{
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (true) {
        const auto result = ::waitpid(pid, &status, WNOHANG);
        if (result == pid || (result < 0 && errno != EINTR))
            return result;
        if (std::chrono::steady_clock::now() >= deadline)
            return 0;
        std::this_thread::sleep_for(5ms);
    }
}

void checkManagedGroupEscalation(std::string_view executable, const std::string& cwd)
{
    // Adopt the grandchild when its leader dies so the fixture can verify its
    // actual wait status and reap it independently of the system's orphan reaper.
    int previousSubreaper = 0;
    check(::prctl(PR_GET_CHILD_SUBREAPER, &previousSubreaper, 0UL, 0UL, 0UL) == 0 &&
          ::prctl(PR_SET_CHILD_SUBREAPER, 1UL, 0UL, 0UL, 0UL) == 0, "could not enable test subreaping");

    ManagedProcesses owner;
    const std::array<std::string_view, 1> arguments{"stubborn-group"};
    const auto launched = owner.start(executable, arguments, cwd, {}, 64, {});
    check(launched.outcome == ManagedProcessOutcome::Started, "stubborn group did not start");
    const auto readiness = owner.readReady(launched.handle, 64, 2000, {});
    std::istringstream pids(readiness.line);
    pid_t leader = 0;
    pid_t descendant = 0;
    check(readiness.outcome == ManagedProcessOutcome::Ready && (pids >> leader >> descendant) &&
          leader > 0 && descendant > 0 && ::getpgid(leader) == leader && ::getpgid(descendant) == leader,
          "stubborn descendant did not share the leader's process group");

    const auto stopped = owner.stop(launched.handle, 100, 500);
    int status = 0;
    const auto waited = waitForGroupMember(descendant, status);
    const bool descendantKilled = waited == descendant && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL;
    if (waited == 0) {
        // Clean up a survivor even when the regression fails.
        ::kill(descendant, SIGKILL);
        waitForGroupMember(descendant, status);
    }

    check(::prctl(PR_SET_CHILD_SUBREAPER, static_cast<unsigned long>(previousSubreaper), 0UL, 0UL, 0UL) == 0,
          "could not restore test subreaping");
    check(stopped.outcome == ManagedProcessOutcome::Stopped && stopped.cleanupError == 0 &&
          stopped.signal == SIGKILL, "managed escalation did not kill and reap the leader");
    check(descendantKilled, "managed escalation did not SIGKILL the same-group descendant");
    noChild();
}

void checkManagedQuota(std::string_view executable, const std::string& cwd)
{
    const std::array<std::string_view, 1> arguments{"descriptors"};
    std::array<std::int64_t, 32> handles{};
    ManagedProcesses owner;
    for (auto& handle : handles) {
        const auto admitted = owner.start(executable, arguments, cwd, {}, 0, {});
        check(admitted.outcome == ManagedProcessOutcome::Started, "managed quota exhausted early");
        handle = admitted.handle;
    }

    ManagedProcesses other;
    const auto refused = other.start(executable, arguments, cwd, {}, 0, {});
    check(refused.outcome == ManagedProcessOutcome::LaunchFailed && refused.systemError == EAGAIN,
          "managed quota did not apply across owners");
    const auto blocking = runProcess(executable, arguments, cwd, 2000, 0, 0, {});
    check(blocking.outcome == ProcessOutcome::Exited && blocking.exitCode == 0 && blocking.cleanupError == 0,
          "managed quota exhausted blocking Process.Run admission");
    for (const auto handle : handles) {
        const auto stopped = owner.stop(handle, 0, 500);
        check(stopped.outcome == ManagedProcessOutcome::Stopped && stopped.cleanupError == 0,
              "managed quota fixture failed to reap its child");
    }
    const auto reused = other.start(executable, arguments, cwd, {}, 0, {});
    check(reused.outcome == ManagedProcessOutcome::Started, "stopped managed children did not release their slots");
    check(other.stop(reused.handle, 0, 500).cleanupError == 0, "reused slot cleanup failed");
    noChild();
}

void verify(std::string_view executable)
{
    const auto cwd = fs::current_path().string();
    const auto descriptors = openDescriptors();

    checkPartialLaunch(executable, cwd);
    checkDeniedSignal(executable, cwd);
    checkManagedOwnership(executable, cwd);
    checkManagedGroupEscalation(executable, cwd);
    checkDeferredManagedCleanup(executable, cwd);
    checkManagedQuota(executable, cwd);
    checkQueuedReadinessAfterExit(executable, cwd);
    const auto failed = runProcess(executable, {}, cwd + "/missing", 500, 10, 10, {});
    check(failed.outcome == ProcessOutcome::LaunchFailed && failed.systemError == ENOENT,
          "working-directory failure was reported as a child exit");
    noChild();

    const auto invalid = runProcess("no-path-lookup", {}, cwd, 500, 10, 10, {});
    check(invalid.outcome == ProcessOutcome::InvalidRequest, "relative executable was accepted");
    const auto nul = runProcess(executable, std::array{std::string_view{"x\0y", 3}}, cwd, 500, 10, 10, {});
    check(nul.outcome == ProcessOutcome::InvalidRequest, "embedded NUL was accepted");

    const int inherited = ::fcntl(STDOUT_FILENO, F_DUPFD, 90);
    check(inherited == 90, "could not reserve the fixture descriptor");
    const auto descriptorsClosed = runProcess(executable, std::array<std::string_view, 1>{"descriptors"},
                                              cwd, 1000, 32, 500, {});
    ::close(inherited);
    check(descriptorsClosed.outcome == ProcessOutcome::Exited && descriptorsClosed.exitCode == 0 &&
          descriptorsClosed.cleanupError == 0, "an unrelated descriptor leaked to the child");
    noChild();

    const auto flood = runProcess(executable, std::array<std::string_view, 1>{"flood"}, cwd, 5000, 0, 13, {});
    check(flood.outcome == ProcessOutcome::Exited && flood.exitCode == 0 && flood.cleanupError == 0 &&
          flood.standardOutput.bytes.empty() && flood.standardOutput.truncated &&
          flood.standardError.bytes == "eeeeeeeeeeeee" && flood.standardError.truncated,
          "zero capacity or independent capture failed");
    noChild();

    const auto signal = runProcess(executable, std::array<std::string_view, 1>{"signal"}, cwd, 1000, 18, 18, {});
    check(signal.outcome == ProcessOutcome::Signalled && signal.signal == SIGTERM && signal.cleanupError == 0,
          "signal was reported as an exit code");
    noChild();

    const auto timed = runProcess(executable, std::array<std::string_view, 1>{"timeout"}, cwd, 200, 64, 128, {});
    check(timed.outcome == ProcessOutcome::TimedOut && timed.cleanupError == 0, "timeout or reap failed");
    noChild();

    CancellationSource source;
    bool sawOutput = false;
    const auto marker = fs::path(cwd) / "writing";
    std::jthread canceller([&] {
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!fs::exists(marker) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(5ms);
        sawOutput = fs::exists(marker);
        source.cancel();
    });
    const auto cancelled = runProcess(executable, std::array<std::string_view, 1>{"cancel"}, cwd, 4000, 64, 128, source.token());
    canceller.join();
    check(sawOutput && cancelled.outcome == ProcessOutcome::Cancelled && cancelled.cleanupError == 0 &&
          cancelled.standardOutput.bytes == std::string(64, 'o') &&
          cancelled.standardError.bytes == std::string(128, 'e'),
          "live cancellation lost admitted output or failed to reap the direct child");
    noChild();
    fs::remove(marker);

    const auto before = runProcess(executable, std::array<std::string_view, 1>{"cancel"}, cwd, 1000, 0, 0, source.token());
    check(before.outcome == ProcessOutcome::Cancelled && !fs::exists(marker), "pre-cancelled call started a child");

    const auto descendant = runProcess(executable, std::array<std::string_view, 1>{"descendant"}, cwd, 2000, 100, 100, {});
    check(descendant.outcome == ProcessOutcome::Exited && descendant.cleanupError == 0 &&
          descendant.standardOutput.bytes == "parent-exited", "descendant-held pipe extended the invocation");
    noChild();
    check(openDescriptors() == descriptors, "an invocation leaked descriptors");
}

}

int main(int argc, char** argv)
{
    try {
        if (argc > 1)
            return childMain(std::span(argv + 1, static_cast<std::size_t>(argc - 1)));
        verify(fs::canonical(argv[0]).string());
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
