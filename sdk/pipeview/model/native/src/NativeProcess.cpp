// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ManagedProcesses.hpp"

#include <pipelang/model/byte_buffer.hpp>
#include <pipelang/model/detail/managed_process_limits.hpp>

// Linux needs the GNU spawn actions for chdir and closefrom. Their
// availability follows the target libc headers, independently of the CPU.
// Keep the desktop target registry and ABI qualification separate.
#if defined(__linux__) && defined(__GLIBC_PREREQ) && defined(_GNU_SOURCE)
#if __GLIBC_PREREQ(2, 34)
#define PIPELANG_GNU_SPAWN_ACTIONS
#endif
#endif

#if defined(PIPELANG_REQUIRE_LINUX_PROCESS) && !defined(PIPELANG_GNU_SPAWN_ACTIONS)
#error "Linux process capability requires glibc 2.34 or newer and GNU spawn actions in the target sysroot"
#endif

#if defined(__APPLE__) || defined(PIPELANG_GNU_SPAWN_ACTIONS)
#define PIPELANG_POSIX_PROCESS_API
#ifdef __APPLE__
#include <crt_externs.h>
#endif
#include "NativeProcessReaper.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <map>
#include <new>
#include <limits>
#include <set>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <system_error>
#include <unistd.h>
#include <utility>
#include <vector>
#endif

namespace pipelang::native_app_v19 {
namespace {

ProcessResult outcome(ProcessOutcome status, int error = 0)
{
    ProcessResult result;
    result.outcome = status;
    result.systemError = error;
    return result;
}

#ifdef PIPELANG_POSIX_PROCESS_API

constexpr std::size_t maximumArgumentBytes = 1024 * 1024;
constexpr auto maximumTimeout = model::detail::maximumProcessTimeout;
constexpr auto pollInterval = std::chrono::milliseconds(10);
constexpr auto reapGrace = std::chrono::milliseconds(250);
using Clock = std::chrono::steady_clock;

class Descriptor {
public:
    Descriptor() = default;
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor() { reset(); }

    int get() const { return value_; }

    void reset(int value = -1)
    {
        if (value_ >= 0)
            ::close(value_);
        value_ = value;
    }

    int moveAboveStandardStreams()
    {
        if (value_ > STDERR_FILENO)
            return 0;
        const int replacement = ::fcntl(value_, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
        if (replacement < 0)
            return errno;
        reset(replacement);
        return 0;
    }

private:
    int value_ = -1;
};

class CapturePipe {
public:
    int open()
    {
        int descriptors[2];
#ifdef __APPLE__
        if (::pipe(descriptors) < 0)
#else
        if (::pipe2(descriptors, O_CLOEXEC) < 0)
#endif
            return errno;
        reader.reset(descriptors[0]);
        writer.reset(descriptors[1]);
#ifdef __APPLE__
        if (::fcntl(reader.get(), F_SETFD, FD_CLOEXEC) < 0 || ::fcntl(writer.get(), F_SETFD, FD_CLOEXEC) < 0)
            return errno;
#endif

        if (const int error = reader.moveAboveStandardStreams())
            return error;
        if (const int error = writer.moveAboveStandardStreams())
            return error;
        if (::fcntl(reader.get(), F_SETFL, O_NONBLOCK) < 0)
            return errno;
        return 0;
    }

    int receive(ProcessCapture& capture, std::size_t maximum)
    {
        std::array<char, 8192> bytes{};
        const auto count = ::read(reader.get(), bytes.data(), bytes.size());
        if (count < 0)
            return errno == EAGAIN || errno == EINTR ? 0 : errno;
        if (count == 0) {
            reader.reset();
            return 0;
        }
        append(capture, maximum, bytes.data(), static_cast<std::size_t>(count));
        return 0;
    }

    // At child completion or termination read only bytes already in the pipe.
    // A descendant holding the write end cannot extend the lifetime of this call.
    int collectQueued(ProcessCapture& capture, std::size_t maximum)
    {
        if (reader.get() < 0)
            return 0;

        int queued = 0;
        if (::ioctl(reader.get(), FIONREAD, &queued) < 0)
            return errno;

        std::array<char, 8192> bytes;
        while (queued > 0) {
            const auto count = ::read(reader.get(), bytes.data(), std::min(static_cast<std::size_t>(queued), bytes.size()));
            if (count < 0 && errno == EINTR)
                continue;
            if (count <= 0)
                return count < 0 ? errno : EIO;
            append(capture, maximum, bytes.data(), static_cast<std::size_t>(count));
            queued -= static_cast<int>(count);
        }
        return 0;
    }

    int drainQueued(ProcessCapture& capture, std::size_t maximum)
    {
        const int error = collectQueued(capture, maximum);
        reader.reset();
        return error;
    }

    Descriptor reader;
    Descriptor writer;

private:
    static void append(ProcessCapture& capture, std::size_t maximum, const char* bytes, std::size_t count)
    {
        const auto kept = std::min(count, maximum - capture.bytes.size());
        capture.bytes.append(bytes, kept);
        capture.truncated |= kept < count;
    }
};

class SpawnActions {
public:
    SpawnActions() = default;
    SpawnActions(const SpawnActions&) = delete;
    SpawnActions& operator=(const SpawnActions&) = delete;
    ~SpawnActions()
    {
        if (hasAttributes_)
            ::posix_spawnattr_destroy(&attributes);
        if (hasFiles_)
            ::posix_spawn_file_actions_destroy(&files);
    }

    int configure(const std::string& directory, int output, int diagnostic)
    {
        int error = ::posix_spawn_file_actions_init(&files);
        if (error)
            return error;
        hasFiles_ = true;

        error = ::posix_spawnattr_init(&attributes);
        if (error)
            return error;
        hasAttributes_ = true;

#if defined(__APPLE__) && __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ >= 260000
        if (const int failure = ::posix_spawn_file_actions_addchdir(&files, directory.c_str()))
#else
        if (const int failure = ::posix_spawn_file_actions_addchdir_np(&files, directory.c_str()))
#endif
            return failure;
        if (const int failure = ::posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0))
            return failure;
        if (const int failure = ::posix_spawn_file_actions_adddup2(&files, output, STDOUT_FILENO))
            return failure;
        if (const int failure = ::posix_spawn_file_actions_adddup2(&files, diagnostic, STDERR_FILENO))
            return failure;
#ifdef __APPLE__
        constexpr short flags = POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_CLOEXEC_DEFAULT;
#else
        constexpr short flags = POSIX_SPAWN_SETPGROUP;
        if (const int failure = ::posix_spawn_file_actions_addclosefrom_np(&files, STDERR_FILENO + 1))
            return failure;
#endif
        if (const int failure = ::posix_spawnattr_setpgroup(&attributes, 0))
            return failure;
        return ::posix_spawnattr_setflags(&attributes, flags);
    }

    posix_spawn_file_actions_t files{};
    posix_spawnattr_t attributes{};

private:
    bool hasFiles_ = false;
    bool hasAttributes_ = false;
};

class Child {
public:
    enum class SignalFailure { WaitOnly, Retain, RetryInBackground };

    struct FinishResult {
        int error = 0;
        bool reapDeferred = false;
    };

    Child(NativeProcessReaper& reaper, NativeProcessReaper::Owner owner)
        : reaper_(reaper), slot_(reaper_.claim(owner)) {}
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    ~Child()
    {
        if (pid_ > 0)
            finish();
        if (slot_)
            reaper_.release(*slot_);
    }

    bool admitted() const { return slot_.has_value(); }
    bool ownsPid() const { return pid_ > 0; }
    void started(pid_t pid) { pid_ = pid; }

    int observe(siginfo_t& status)
    {
        if (::waitid(P_PID, static_cast<id_t>(pid_), &status, WEXITED | WNOHANG | WNOWAIT) == 0)
            return 0;
        const int error = errno;
        if (error == EINTR) {
            status = {};
            return 0;
        }
        if (error == ECHILD)
            pid_ = -1;
        return error;
    }

    int terminate() const noexcept
    {
        const int groupResult = ::kill(-pid_, SIGTERM);
        const int groupError = groupResult < 0 && errno != ESRCH ? errno : 0;
#ifdef __APPLE__
        if (groupError == EPERM && onlyExitedLeader(pid_))
            return 0;
#endif
        if (groupResult == 0 && ::getpgid(pid_) == pid_)
            return 0;

        const int directResult = ::kill(pid_, SIGTERM);
        return directResult < 0 && errno != ESRCH ? errno : groupError;
    }

    // Keep the leader waitable until after signalling so its numeric PID
    // cannot be reused for an unrelated process group.
    FinishResult finish(std::chrono::milliseconds limit = reapGrace, int* status = nullptr,
               SignalFailure onSignalFailure = SignalFailure::WaitOnly) noexcept
    {
        if (pid_ < 0)
            return {};

        const auto signalErrors = killOwnedProcess(pid_);
        const int signalError = signalErrors.first();
        if (signalError && onSignalFailure != SignalFailure::WaitOnly) {
            const bool handoff = onSignalFailure == SignalFailure::RetryInBackground;
            if (handoff)
                defer(true);
            return {signalError, handoff};
        }

        const auto deadline = Clock::now() + limit;
        int waitError = 0;
        while (true) {
            const auto wait = tryReapProcess(pid_, status);
            if (wait.finished) {
                pid_ = -1;
                return {signalError ? signalError : wait.error};
            }
            waitError = wait.error;
            if (signalErrors.child || waitError || Clock::now() >= deadline)
                break;
            std::this_thread::sleep_until(std::min(deadline, Clock::now() + pollInterval));
        }

        defer(false);

        const int error = waitError ? waitError : ETIMEDOUT;
        return {signalError ? signalError : error, true};
    }

private:
    void defer(bool retryTermination) noexcept
    {
        reaper_.defer(*slot_, pid_, retryTermination);
        slot_.reset();
        pid_ = -1;
    }

    NativeProcessReaper& reaper_;
    std::optional<std::size_t> slot_;
    pid_t pid_ = -1;
};

bool validPath(std::string_view path)
{
    return !path.empty() && path.front() == '/' && path.find('\0') == std::string_view::npos;
}

bool copyArguments(std::string_view executable, std::span<const std::string_view> arguments,
                   std::vector<std::string>& values)
{
    std::size_t argumentBytes = executable.size();
    values.reserve(arguments.size() + 1);
    values.emplace_back(executable);
    for (const auto argument : arguments) {
        if (argument.size() >= maximumArgumentBytes - argumentBytes ||
            argument.find('\0') != std::string_view::npos) {
            return false;
        }
        argumentBytes += argument.size() + 1;
        values.emplace_back(argument);
    }
    return true;
}

std::vector<char*> pointers(std::vector<std::string>& values)
{
    std::vector<char*> argv;
    argv.reserve(values.size() + 1);
    for (auto& value : values)
        argv.push_back(value.data());
    argv.push_back(nullptr);
    return argv;
}

ProcessResult monitor(Child& child, CapturePipe& output, CapturePipe& diagnostic,
                      Clock::time_point deadline, std::size_t stdoutLimit, std::size_t stderrLimit,
                      const model::CancellationToken& cancellation)
{
    ProcessResult result;
    while (true) {
        siginfo_t status{};
        if (const int error = child.observe(status)) {
            result.outcome = ProcessOutcome::Failed;
            result.systemError = error;
            break;
        }
        if (status.si_pid != 0) {
            if (status.si_code == CLD_EXITED) {
                result.outcome = ProcessOutcome::Exited;
                result.exitCode = status.si_status;
            } else {
                result.outcome = ProcessOutcome::Signalled;
                result.signal = status.si_status;
            }
            break;
        }
        if (cancellation.is_cancelled()) {
            result.outcome = ProcessOutcome::Cancelled;
            break;
        }

        const auto remaining = deadline - Clock::now();
        if (remaining <= Clock::duration::zero()) {
            result.outcome = ProcessOutcome::TimedOut;
            break;
        }

        std::array<pollfd, 2> pipes{{{output.reader.get(), POLLIN, 0}, {diagnostic.reader.get(), POLLIN, 0}}};
        const auto wait = std::min(pollInterval, std::chrono::ceil<std::chrono::milliseconds>(remaining));
        const int ready = ::poll(pipes.data(), pipes.size(), static_cast<int>(wait.count()));
        if (ready < 0 && errno == EINTR)
            continue;

        int error = ready < 0 ? errno : 0;
        if (error == 0 && pipes[0].revents)
            error = output.receive(result.standardOutput, stdoutLimit);
        if (error == 0 && pipes[1].revents)
            error = diagnostic.receive(result.standardError, stderrLimit);
        if (error) {
            result.outcome = ProcessOutcome::Failed;
            result.systemError = error;
            break;
        }
    }

    result.cleanupError = child.finish().error;
    const int stdoutError = output.drainQueued(result.standardOutput, stdoutLimit);
    const int stderrError = diagnostic.drainQueued(result.standardError, stderrLimit);
    if (result.cleanupError == 0)
        result.cleanupError = stdoutError ? stdoutError : stderrError;
    return result;
}

#endif

}

ProcessResult runProcess(std::string_view executable, std::span<const std::string_view> arguments,
                         std::string_view directory, std::int64_t timeoutMilliseconds,
                         std::int64_t stdoutLimit, std::int64_t stderrLimit,
                         const model::CancellationToken& cancellation)
{
#ifdef PIPELANG_POSIX_PROCESS_API
    const auto validLimit = [](std::int64_t limit) {
        return limit >= 0 && static_cast<std::uint64_t>(limit) <= model::maximumByteBufferBytes;
    };
    const auto timeout = std::chrono::milliseconds(timeoutMilliseconds);
    if (!validPath(executable) || !validPath(directory) || timeout <= std::chrono::milliseconds::zero() ||
        timeout > maximumTimeout || !validLimit(stdoutLimit) || !validLimit(stderrLimit) ||
        arguments.size() > maximumProcessArguments || executable.size() > maximumArgumentBytes ||
        directory.size() > maximumArgumentBytes) {
        return outcome(ProcessOutcome::InvalidRequest);
    }
    if (cancellation.is_cancelled())
        return outcome(ProcessOutcome::Cancelled);

    std::vector<std::string> values;
    if (!copyArguments(executable, arguments, values))
        return outcome(ProcessOutcome::InvalidRequest);
    auto argv = pointers(values);

    CapturePipe output;
    CapturePipe diagnostic;
    SpawnActions setup;
    int error = output.open();
    if (error == 0)
        error = diagnostic.open();
    if (error == 0)
        error = setup.configure(std::string(directory), output.writer.get(), diagnostic.writer.get());
    if (error != 0)
        return outcome(ProcessOutcome::LaunchFailed, error);

    if (cancellation.is_cancelled())
        return outcome(ProcessOutcome::Cancelled);
    NativeProcessReaper* reaper;
    try {
        reaper = &NativeProcessReaper::instance();
    } catch (const std::system_error& failure) {
        return outcome(ProcessOutcome::LaunchFailed, failure.code().value());
    }
    Child child(*reaper, NativeProcessReaper::Owner::Blocking);
    if (!child.admitted())
        return outcome(ProcessOutcome::LaunchFailed, EAGAIN);

    const auto deadline = Clock::now() + timeout;
    pid_t pid = -1;
#ifdef __APPLE__
    auto* inherited = *_NSGetEnviron();
#else
    auto* inherited = environ;
#endif
    error = ::posix_spawn(&pid, values.front().c_str(), &setup.files, &setup.attributes, argv.data(), inherited);
    if (error != 0)
        return outcome(ProcessOutcome::LaunchFailed, error);

    child.started(pid);
    output.writer.reset();
    diagnostic.writer.reset();
    return monitor(child, output, diagnostic, deadline, static_cast<std::size_t>(stdoutLimit),
                   static_cast<std::size_t>(stderrLimit), cancellation);
#else
    static_cast<void>(executable);
    static_cast<void>(arguments);
    static_cast<void>(directory);
    static_cast<void>(timeoutMilliseconds);
    static_cast<void>(stdoutLimit);
    static_cast<void>(stderrLimit);
    static_cast<void>(cancellation);
    return outcome(ProcessOutcome::Unsupported);
#endif
}

namespace {

using ManagedOutcome = ManagedProcessOutcome;

ManagedProcessResult managedOutcome(ManagedOutcome outcome, int error = 0)
{
    ManagedProcessResult result{};
    result.outcome = outcome;
    result.systemError = error;
    return result;
}

#ifdef PIPELANG_POSIX_PROCESS_API

struct ManagedChild {
    explicit ManagedChild(NativeProcessReaper& reaper, std::size_t limit)
        : child(reaper, NativeProcessReaper::Owner::Managed), stderrLimit(limit)
    {
        stderrCapture.bytes.reserve(limit);
    }

    ~ManagedChild()
    {
        stopDraining();
        child.finish(std::chrono::milliseconds::zero(), nullptr, Child::SignalFailure::RetryInBackground);
    }

    void startDraining()
    {
        drainer = std::jthread([this](std::stop_token stop) {
            ProcessCapture discarded;
            while (!stop.stop_requested()) {
                if (output.reader.get() < 0 && diagnostic.reader.get() < 0)
                    return;
                if (const int error = pollStreams(pollInterval, discarded, 0)) {
                    if (drainError == 0)
                        drainError = error;
                    return;
                }
            }
        });
    }

    void stopDraining()
    {
        if (!drainer.joinable())
            return;
        drainer.request_stop();
        drainer.join();
    }

    int pollStreams(std::chrono::milliseconds wait, ProcessCapture& line, std::size_t maximum)
    {
        std::array<pollfd, 2> streams{{{output.reader.get(), POLLIN, 0}, {diagnostic.reader.get(), POLLIN, 0}}};
        const int ready = ::poll(streams.data(), streams.size(), static_cast<int>(wait.count()));
        if (ready < 0)
            return errno == EINTR ? 0 : errno;
        if (streams[1].revents) {
            if (const int error = diagnostic.receive(stderrCapture, stderrLimit))
                return error;
        }
        if (streams[0].revents)
            return output.receive(line, maximum);
        return 0;
    }

    Child child;
    CapturePipe output;
    CapturePipe diagnostic;
    std::size_t stderrLimit;
    ProcessCapture stderrCapture;
    bool readinessRead = false;
    int drainError = 0;
    std::jthread drainer;
};

bool validDuration(std::int64_t duration)
{
    return duration > 0 && std::chrono::milliseconds(duration) <= maximumTimeout;
}

bool copyEnvironment(std::span<const std::string_view> environment, std::vector<std::string>& values)
{
    std::set<std::string_view> names;
    std::size_t totalBytes = 0;
    for (const auto entry : environment) {
        const auto separator = entry.find('=');
        if (separator == 0 || separator == std::string_view::npos ||
            entry.find('\0') != std::string_view::npos || entry.size() >= maximumArgumentBytes - totalBytes ||
            !names.insert(entry.substr(0, separator)).second) {
            return false;
        }
        totalBytes += entry.size() + 1;
        values.emplace_back(entry);
    }
    return true;
}

std::int64_t nextManagedHandle()
{
    static std::atomic<std::int64_t> next{1};
    auto handle = next.load(std::memory_order_relaxed);
    while (handle < std::numeric_limits<std::int64_t>::max()) {
        if (next.compare_exchange_weak(handle, handle + 1, std::memory_order_relaxed))
            return handle;
    }
    return 0;
}

#endif

}

struct ManagedProcesses::Children {
#ifdef PIPELANG_POSIX_PROCESS_API
    std::map<std::int64_t, std::unique_ptr<ManagedChild>> live;
#endif
};

ManagedProcesses::ManagedProcesses() = default;
ManagedProcesses::~ManagedProcesses() = default;

ManagedProcessResult ManagedProcesses::start([[maybe_unused]] std::string_view executable,
    [[maybe_unused]] std::span<const std::string_view> arguments, [[maybe_unused]] std::string_view directory,
    [[maybe_unused]] std::span<const std::string_view> environment, [[maybe_unused]] std::int64_t stderrLimit,
    [[maybe_unused]] const model::CancellationToken& cancellation)
{
#ifdef PIPELANG_POSIX_PROCESS_API
    if (!validPath(executable) || !validPath(directory) || executable.size() > maximumArgumentBytes ||
        directory.size() > maximumArgumentBytes || arguments.size() > maximumProcessArguments ||
        environment.size() > maximumProcessArguments || stderrLimit < 0 ||
        static_cast<std::uint64_t>(stderrLimit) > model::maximumByteBufferBytes)
        return managedOutcome(ManagedOutcome::InvalidRequest);
    if (cancellation.is_cancelled())
        return managedOutcome(ManagedOutcome::Cancelled);

    std::vector<std::string> argumentValues;
    std::vector<std::string> environmentValues;
    if (!copyArguments(executable, arguments, argumentValues) || !copyEnvironment(environment, environmentValues))
        return managedOutcome(ManagedOutcome::InvalidRequest);
    auto argv = pointers(argumentValues);
    auto envp = pointers(environmentValues);

    const auto handle = nextManagedHandle();
    if (handle == 0)
        return managedOutcome(ManagedOutcome::LaunchFailed, EAGAIN);

    NativeProcessReaper* reaper;
    try {
        reaper = &NativeProcessReaper::instance();
    } catch (const std::system_error& failure) {
        return managedOutcome(ManagedOutcome::LaunchFailed, failure.code().value());
    }
    auto process = std::make_unique<ManagedChild>(*reaper, static_cast<std::size_t>(stderrLimit));
    if (!process->child.admitted())
        return managedOutcome(ManagedOutcome::LaunchFailed, EAGAIN);

    SpawnActions setup;
    int error = process->output.open();
    if (error == 0)
        error = process->diagnostic.open();
    if (error == 0)
        error = setup.configure(std::string(directory), process->output.writer.get(), process->diagnostic.writer.get());
    if (error != 0)
        return managedOutcome(ManagedOutcome::LaunchFailed, error);
    if (cancellation.is_cancelled())
        return managedOutcome(ManagedOutcome::Cancelled);

    pid_t pid = -1;
    error = ::posix_spawn(&pid, argumentValues.front().c_str(), &setup.files, &setup.attributes, argv.data(), envp.data());
    if (error != 0)
        return managedOutcome(ManagedOutcome::LaunchFailed, error);

    process->child.started(pid);
    process->output.writer.reset();
    process->diagnostic.writer.reset();
    if (!children_)
        children_ = std::make_unique<Children>();
    children_->live.emplace(handle, std::move(process));

    auto result = managedOutcome(ManagedOutcome::Started);
    result.handle = handle;
    return result;
#else
    return managedOutcome(ManagedOutcome::Unsupported);
#endif
}

ManagedProcessResult ManagedProcesses::readReady([[maybe_unused]] std::int64_t handle,
    [[maybe_unused]] std::int64_t maximumBytes, [[maybe_unused]] std::int64_t timeoutMilliseconds,
    [[maybe_unused]] const model::CancellationToken& cancellation)
{
#ifdef PIPELANG_POSIX_PROCESS_API
    if (!children_ || !validDuration(timeoutMilliseconds) || maximumBytes <= 0 ||
        static_cast<std::uint64_t>(maximumBytes) > model::maximumByteBufferBytes)
        return managedOutcome(ManagedOutcome::InvalidRequest);
    const auto found = children_->live.find(handle);
    if (found == children_->live.end() || found->second->readinessRead)
        return managedOutcome(ManagedOutcome::InvalidRequest);

    auto& process = *found->second;
    process.readinessRead = true;
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMilliseconds);
    const auto maximum = static_cast<std::size_t>(maximumBytes);
    ProcessCapture line;
    auto result = managedOutcome(ManagedOutcome::Failed);
    result.handle = handle;
    while (true) {
        if (cancellation.is_cancelled()) {
            result.outcome = ManagedOutcome::Cancelled;
            break;
        }
        const auto remaining = deadline - Clock::now();
        if (remaining <= Clock::duration::zero()) {
            result.outcome = ManagedOutcome::TimedOut;
            break;
        }

        siginfo_t status{};
        const int observed = process.child.observe(status);
        if (observed) {
            result.systemError = observed;
            break;
        }
        const bool exited = status.si_pid != 0;
        const auto wait = std::min(pollInterval, std::chrono::ceil<std::chrono::milliseconds>(remaining));
        // Once exit is observed, examine the complete snapshot of queued stdout.
        // A descendant holding the pipe open cannot prolong the readiness read.
        const int readError = exited ? process.output.collectQueued(line, maximum) :
            process.pollStreams(wait, line, maximum);
        if (readError) {
            result.systemError = readError;
            break;
        }

        const auto newline = line.bytes.find('\n');
        if (newline != std::string::npos) {
            line.bytes.resize(newline);
            result.line = std::move(line.bytes);
            result.outcome = ManagedOutcome::Ready;
            break;
        }
        if (line.bytes.size() == maximum) {
            result.outcome = ManagedOutcome::OutputLimit;
            break;
        }
        if (exited) {
            if (status.si_code == CLD_EXITED) {
                result.outcome = ManagedOutcome::Exited;
                result.exitCode = status.si_status;
            } else {
                result.outcome = ManagedOutcome::Signalled;
                result.signal = status.si_status;
            }
            break;
        }
    }
    if (const int error = process.diagnostic.collectQueued(process.stderrCapture, process.stderrLimit)) {
        process.drainError = error;
        if (result.outcome == ManagedOutcome::Ready) {
            result.outcome = ManagedOutcome::Failed;
            result.systemError = error;
        }
    }
    result.standardError = process.stderrCapture;
    try {
        process.startDraining();
    } catch (const std::system_error& failure) {
        process.drainError = failure.code().value();
        if (result.outcome == ManagedOutcome::Ready) {
            result.outcome = ManagedOutcome::Failed;
            result.systemError = failure.code().value();
        }
    }
    return result;
#else
    return managedOutcome(ManagedOutcome::Unsupported);
#endif
}

ManagedProcessResult ManagedProcesses::stop([[maybe_unused]] std::int64_t handle,
    [[maybe_unused]] std::int64_t graceMilliseconds, [[maybe_unused]] std::int64_t reapMilliseconds)
{
#ifdef PIPELANG_POSIX_PROCESS_API
    if (!children_ || !model::detail::validStopTimeouts(graceMilliseconds, reapMilliseconds))
        return managedOutcome(ManagedOutcome::InvalidRequest);
    const auto found = children_->live.find(handle);
    if (found == children_->live.end())
        return managedOutcome(ManagedOutcome::InvalidRequest);

    auto& process = *found->second;
    process.readinessRead = true;
    process.stopDraining();
    auto result = managedOutcome(ManagedOutcome::Stopped);
    result.handle = handle;
    siginfo_t observed{};
    result.cleanupError = process.child.observe(observed);
    if (result.cleanupError == 0 && graceMilliseconds > 0) {
        result.cleanupError = process.child.terminate();
        const auto deadline = Clock::now() + std::chrono::milliseconds(graceMilliseconds);
        ProcessCapture discarded;
        // Preserve the entire grace period for group members, even after the leader exits.
        while (Clock::now() < deadline) {
            const auto remaining = std::max(Clock::duration::zero(), deadline - Clock::now());
            const auto wait = std::min(pollInterval, std::chrono::ceil<std::chrono::milliseconds>(remaining));
            if (const int error = process.pollStreams(wait, discarded, 0)) {
                if (result.cleanupError == 0)
                    result.cleanupError = error;
                std::this_thread::sleep_until(deadline);
                break;
            }
        }
    }
    int status = 0;
    const auto finished = process.child.finish(std::chrono::milliseconds(reapMilliseconds), &status,
                                               Child::SignalFailure::Retain);
    if (process.child.ownsPid()) {
        // Retain the unreaped leader and its group identity for a subsequent Stop.
        result.outcome = ManagedOutcome::Failed;
        result.cleanupError = finished.error;
        const int drainError = process.diagnostic.collectQueued(process.stderrCapture, process.stderrLimit);
        if (process.drainError == 0)
            process.drainError = drainError;
        try {
            result.standardError = process.stderrCapture;
        } catch (const std::bad_alloc&) {
            result.standardError.truncated = true;
        }
        try {
            process.startDraining();
        } catch (const std::system_error& failure) {
            process.drainError = failure.code().value();
        } catch (const std::bad_alloc&) {
            process.drainError = ENOMEM;
        }
        return result;
    }

    if (result.cleanupError == 0)
        result.cleanupError = finished.error;
    if (finished.reapDeferred) {
        result.outcome = ManagedOutcome::ReapDeferred;
    } else if (finished.error == 0 && observed.si_pid != 0) {
        result.exitCode = observed.si_code == CLD_EXITED ? observed.si_status : 0;
        result.signal = observed.si_code == CLD_EXITED ? 0 : observed.si_status;
    } else if (finished.error == 0) {
        result.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : 0;
        result.signal = WIFSIGNALED(status) ? WTERMSIG(status) : 0;
    }
    const int drainError = process.diagnostic.drainQueued(process.stderrCapture, process.stderrLimit);
    if (result.cleanupError == 0)
        result.cleanupError = drainError;
    if (result.cleanupError == 0)
        result.cleanupError = process.drainError;
    result.standardError = std::move(process.stderrCapture);
    children_->live.erase(found);
    return result;
#else
    return managedOutcome(ManagedOutcome::Unsupported);
#endif
}

}
