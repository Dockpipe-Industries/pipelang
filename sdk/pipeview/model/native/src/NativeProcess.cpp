// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeProcess.hpp"

#include <pipelang/model/byte_buffer.hpp>

#if defined(__linux__) && defined(__x86_64__) && defined(__GLIBC__) && (__GLIBC__ > 2 || __GLIBC_MINOR__ >= 34)
#define PIPELANG_LINUX_PROCESS_API
#include "NativeProcessReaper.hpp"
#include <algorithm>
#include <array>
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

#ifdef PIPELANG_LINUX_PROCESS_API

constexpr std::size_t maximumArgumentBytes = 1024 * 1024;
constexpr auto maximumTimeout = std::chrono::hours(24);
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
        if (::pipe2(descriptors, O_CLOEXEC) < 0)
            return errno;
        reader.reset(descriptors[0]);
        writer.reset(descriptors[1]);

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
        std::array<char, 8192> bytes;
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
    int drainQueued(ProcessCapture& capture, std::size_t maximum)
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
        reader.reset();
        return 0;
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

        if (const int failure = ::posix_spawn_file_actions_addchdir_np(&files, directory.c_str()))
            return failure;
        if (const int failure = ::posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0))
            return failure;
        if (const int failure = ::posix_spawn_file_actions_adddup2(&files, output, STDOUT_FILENO))
            return failure;
        if (const int failure = ::posix_spawn_file_actions_adddup2(&files, diagnostic, STDERR_FILENO))
            return failure;
        if (const int failure = ::posix_spawn_file_actions_addclosefrom_np(&files, STDERR_FILENO + 1))
            return failure;
        if (const int failure = ::posix_spawnattr_setpgroup(&attributes, 0))
            return failure;
        return ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    }

    posix_spawn_file_actions_t files{};
    posix_spawnattr_t attributes{};

private:
    bool hasFiles_ = false;
    bool hasAttributes_ = false;
};

class Child {
public:
    explicit Child(NativeProcessReaper& reaper) : reaper_(reaper), slot_(reaper_.claim()) {}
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

    // Keep the leader waitable until after signalling so its numeric PID
    // cannot be reused for an unrelated process group.
    int finish() noexcept
    {
        if (pid_ < 0)
            return 0;

        const int groupResult = ::kill(-pid_, SIGKILL);
        const int groupError = groupResult < 0 && errno != ESRCH ? errno : 0;
        // The child can leave the initial group. It still belongs to this owner.
        const int directResult = ::kill(pid_, SIGKILL);
        const int directError = directResult < 0 && errno != ESRCH ? errno : 0;

        const auto deadline = Clock::now() + reapGrace;
        int waitError = 0;
        while (true) {
            const auto wait = tryReapProcess(pid_);
            if (wait.finished) {
                pid_ = -1;
                const int signalError = directError ? directError : groupError;
                return signalError ? signalError : wait.error;
            }
            waitError = wait.error;
            if (directError || waitError || Clock::now() >= deadline)
                break;
            std::this_thread::sleep_until(std::min(deadline, Clock::now() + pollInterval));
        }

        reaper_.defer(*slot_, pid_);
        slot_.reset();
        pid_ = -1;

        if (directError)
            return directError;
        if (groupError)
            return groupError;
        return waitError ? waitError : ETIMEDOUT;
    }

private:
    NativeProcessReaper& reaper_;
    std::optional<std::size_t> slot_;
    pid_t pid_ = -1;
};

bool validPath(std::string_view path)
{
    return !path.empty() && path.front() == '/' && path.find('\0') == std::string_view::npos;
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

    result.cleanupError = child.finish();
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
#ifdef PIPELANG_LINUX_PROCESS_API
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

    std::size_t argumentBytes = executable.size();
    std::vector<std::string> values;
    values.reserve(arguments.size() + 1);
    values.emplace_back(executable);
    for (const auto argument : arguments) {
        if (argument.size() >= maximumArgumentBytes - argumentBytes ||
            argument.find('\0') != std::string_view::npos) {
            return outcome(ProcessOutcome::InvalidRequest);
        }
        argumentBytes += argument.size() + 1;
        values.emplace_back(argument);
    }
    std::vector<char*> argv;
    argv.reserve(values.size() + 1);
    for (auto& value : values)
        argv.push_back(value.data());
    argv.push_back(nullptr);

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
    Child child(*reaper);
    if (!child.admitted())
        return outcome(ProcessOutcome::LaunchFailed, EAGAIN);

    const auto deadline = Clock::now() + timeout;
    pid_t pid = -1;
    error = ::posix_spawn(&pid, values.front().c_str(), &setup.files, &setup.attributes, argv.data(), environ);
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

}
