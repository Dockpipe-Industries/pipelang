// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ManagedProcesses.hpp"
#include "../../../../../src/native/support/WindowsProcessPlatform.hpp"
#include <pipelang/model/byte_buffer.hpp>
#include <pipelang/model/detail/managed_process_limits.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <thread>

namespace pipelang::native_app_v19 {
namespace {

using namespace windows_process;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using Outcome = ManagedProcessOutcome;

bool validLimit(std::int64_t value)
{
    return value >= 0 && static_cast<std::uint64_t>(value) <= model::maximumByteBufferBytes;
}

bool validDuration(std::int64_t value)
{
    return value > 0 && value <= model::detail::maximumProcessTimeoutMilliseconds;
}

bool validPath(std::string_view path)
{
    return path.size() >= 3 && path.size() < 131072 && path[1] == ':' &&
        (path[2] == '\\' || path[2] == '/') && path.find('\0') == std::string_view::npos;
}

struct CaseInsensitive {
    bool operator()(const std::wstring& left, const std::wstring& right) const
    {
        return CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

struct Launch {
    std::wstring executable;
    std::wstring directory;
    std::wstring command;
    std::wstring environment;

    /// Validate and encode the command, working directory and environment before launch.
    bool prepare(std::string_view path,
        std::span<const std::string_view> arguments,
        std::string_view workingDirectory,
        std::span<const std::string_view> variables)
    {
        if (!validPath(path) || !validPath(workingDirectory) || arguments.size() > maximumProcessArguments ||
            variables.size() > maximumProcessArguments)
            return false;
        try {
            executable = wide(path);
            directory = wide(workingDirectory);
            command = quoted(path);
            for (const auto argument : arguments) {
                if (argument.size() >= 131072)
                    return false;
                command += L' ';
                command += quoted(argument);
                if (command.size() >= 32767)
                    return false;
            }

            std::map<std::wstring, std::wstring, CaseInsensitive> entries;
            std::size_t total = 0;
            for (const auto variable : variables) {
                const auto separator = variable.find('=');
                if (!separator || separator == std::string_view::npos || variable.size() >= 1048576 - total)
                    return false;
                total += variable.size() + 1;
                if (!entries.emplace(wide(variable.substr(0, separator)), wide(variable)).second)
                    return false;
            }
            for (const auto& entry : entries) {
                environment += entry.second;
                environment += L'\0';
            }
            if (entries.empty())
                environment += L'\0';
            return command.size() < 32767;
        } catch (const std::runtime_error&) {
            return false;
        }
    }
};

struct Capture {
    Handle reader;
    ProcessCapture data;
    std::size_t limit = 0;

    DWORD drain()
    {
        if (!reader.get())
            return 0;
        DWORD available = 0;
        if (!PeekNamedPipe(reader.get(), nullptr, 0, nullptr, &available, nullptr)) {
            const auto error = GetLastError();
            if (error != ERROR_BROKEN_PIPE)
                return error;
            reader.close();
            return 0;
        }
        // Drain one bounded snapshot. Writers cannot postpone a deadline.
        std::array<char, 8192> buffer;
        while (available) {
            DWORD count = 0;
            const DWORD chunk = std::min<DWORD>(available, buffer.size());
            if (!ReadFile(reader.get(), buffer.data(), chunk, &count, nullptr))
                return GetLastError();
            if (!count)
                return ERROR_READ_FAULT;
            const auto kept = std::min<std::size_t>(limit - data.bytes.size(), count);
            data.bytes.append(buffer.data(), kept);
            data.truncated |= kept < count;
            available -= count;
        }
        return 0;
    }
};

class Child {
public:
    DWORD start(Launch& launch, bool inherit)
    {
        try {
            Handle outputWriter;
            Handle errorWriter;
            pipe(output.reader, outputWriter, false);
            pipe(diagnostic.reader, errorWriter, false);
            SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
            Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (input.get() == INVALID_HANDLE_VALUE)
                return GetLastError();
            *job.address() = CreateJobObjectW(nullptr, nullptr);
            if (!job.get())
                return GetLastError();
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
                return GetLastError();

            const std::array handles{input.get(), outputWriter.get(), errorWriter.get()};
            Attributes attributes(handles);
            STARTUPINFOEXW startup{};
            startup.StartupInfo.cb = sizeof(startup);
            startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdInput = handles[0];
            startup.StartupInfo.hStdOutput = handles[1];
            startup.StartupInfo.hStdError = handles[2];
            startup.lpAttributeList = attributes.get();
            PROCESS_INFORMATION child{};
            constexpr DWORD flags = CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT |
                EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW;
            if (!CreateProcessW(launch.executable.c_str(), launch.command.data(), nullptr, nullptr, TRUE,
                                flags, inherit ? nullptr : launch.environment.data(), launch.directory.c_str(),
                                &startup.StartupInfo, &child))
                return GetLastError();
            *process.address() = child.hProcess;
            Handle thread(child.hThread);
            if (!AssignProcessToJobObject(job.get(), process.get()) || ResumeThread(thread.get()) == DWORD(-1)) {
                const auto error = GetLastError();
                TerminateProcess(process.get(), 1);
                WaitForSingleObject(process.get(), 1000);
                return error;
            }
            return 0;
        } catch (const std::runtime_error&) {
            return ERROR_OPEN_FAILED;
        }
    }

    DWORD drain()
    {
        if (const auto error = output.drain())
            return error;
        return diagnostic.drain();
    }

    /// Wait for the child process to exit within the timeout.
    DWORD wait(DWORD duration) const
    {
        return WaitForSingleObject(process.get(), duration);
    }

    /// Terminate the process job and drain buffered output within the shutdown timeout.
    DWORD finish(DWORD timeout)
    {
        if (!TerminateJobObject(job.get(), 1))
            return GetLastError();
        const auto result = wait(timeout);
        if (result == WAIT_FAILED)
            return GetLastError();
        if (result == WAIT_TIMEOUT)
            return WAIT_TIMEOUT;
        return drain();
    }

    /// Drain the managed child output until the owning process requests shutdown.
    void background()
    {
        output.data.bytes.clear();
        output.limit = 0;
        drainer = std::jthread([this](std::stop_token stop) {
            while (!stop.stop_requested()) {
                drainError = drain();
                if (drainError || (!output.reader.get() && !diagnostic.reader.get()))
                    return;
                // A descendant can keep either writer alive after the leader exits.
                std::this_thread::sleep_for(10ms);
            }
        });
    }

    Handle job;
    Handle process;
    Capture output;
    Capture diagnostic;
    bool read = false;
    DWORD drainError = 0;
    std::jthread drainer;
};

ManagedProcessResult managed(Outcome outcome, int error = 0)
{
    ManagedProcessResult result{};
    result.outcome = outcome;
    result.systemError = error;
    return result;
}

}

struct ManagedProcesses::Children {
    std::map<std::int64_t, std::unique_ptr<Child>> live;
};

ManagedProcesses::ManagedProcesses() = default;
ManagedProcesses::~ManagedProcesses() = default;

/// Run the child under a deadline and drain both bounded output streams.
static ProcessResult runChild(std::string_view executable,
    std::span<const std::string_view> arguments,
    std::string_view directory,
    std::int64_t timeoutMilliseconds,
    std::int64_t stdoutLimit,
    std::int64_t stderrLimit,
    const std::function<bool()>& cancelled,
    std::span<const std::string_view> environment,
    bool inherit)
{
    ProcessResult result;
    Launch launch;
    if (!validLimit(stdoutLimit) || !validLimit(stderrLimit) || !validDuration(timeoutMilliseconds) ||
        !launch.prepare(executable, arguments, directory, environment)) {
        result.outcome = ProcessOutcome::InvalidRequest;
        return result;
    }
    if (cancelled && cancelled()) {
        result.outcome = ProcessOutcome::Cancelled;
        return result;
    }
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMilliseconds);
    Child child;
    child.output.limit = stdoutLimit;
    child.diagnostic.limit = stderrLimit;
    result.systemError = child.start(launch, inherit);
    if (result.systemError)
        return result;
    result.outcome = ProcessOutcome::Failed;
    for (;;) {
        if (cancelled && cancelled()) {
            result.outcome = ProcessOutcome::Cancelled;
            break;
        }
        if (Clock::now() >= deadline) {
            result.outcome = ProcessOutcome::TimedOut;
            break;
        }
        result.systemError = child.drain();
        if (result.systemError)
            break;
        const auto state = child.wait(5);
        if (state == WAIT_TIMEOUT)
            continue;
        DWORD code = 0;
        if (state == WAIT_FAILED || !GetExitCodeProcess(child.process.get(), &code)) {
            result.systemError = GetLastError();
            break;
        }
        result.outcome = ProcessOutcome::Exited;
        result.exitCode = static_cast<int>(code);
        break;
    }
    result.cleanupError = child.finish(250);
    result.standardOutput = std::move(child.output.data);
    result.standardError = std::move(child.diagnostic.data);
    return result;
}

ProcessResult runProcess(std::string_view executable,
    std::span<const std::string_view> arguments,
    std::string_view directory,
    std::int64_t timeoutMilliseconds,
    std::int64_t stdoutLimit,
    std::int64_t stderrLimit,
    const model::CancellationToken& cancellation)
{
    return runChild(executable, arguments, directory, timeoutMilliseconds, stdoutLimit, stderrLimit,
        [&] { return cancellation.is_cancelled(); }, {}, true);
}

ProcessResult runIsolatedProcess(std::string_view executable,
    std::span<const std::string_view> arguments,
    std::string_view directory,
    std::span<const std::string_view> environment,
    std::int64_t timeoutMilliseconds,
    std::int64_t stdoutLimit,
    std::int64_t stderrLimit,
    const std::function<bool()>& cancelled)
{
    return runChild(executable, arguments, directory, timeoutMilliseconds, stdoutLimit, stderrLimit,
        cancelled, environment, false);
}

/// Start a managed child and retain its process and pipe handles.
ManagedProcessResult ManagedProcesses::start(std::string_view executable,
    std::span<const std::string_view> arguments,
    std::string_view directory,
    std::span<const std::string_view> environment,
    std::int64_t stderrLimit,
    const model::CancellationToken& cancellation)
{
    Launch launch;
    if (!validLimit(stderrLimit) || !launch.prepare(executable, arguments, directory, environment))
        return managed(Outcome::InvalidRequest);
    if (cancellation.is_cancelled())
        return managed(Outcome::Cancelled);
    if (!children_)
        children_ = std::make_unique<Children>();
    if (children_->live.size() >= 64)
        return managed(Outcome::LaunchFailed, ERROR_TOO_MANY_OPEN_FILES);
    auto child = std::make_unique<Child>();
    child->diagnostic.limit = stderrLimit;
    child->diagnostic.data.bytes.reserve(stderrLimit);
    if (const auto error = child->start(launch, false))
        return managed(Outcome::LaunchFailed, error);
    static std::atomic<std::int64_t> sequence{1};
    auto result = managed(Outcome::Started);
    result.handle = sequence.fetch_add(1, std::memory_order_relaxed);
    if (result.handle <= 0)
        return managed(Outcome::Failed, ERROR_ARITHMETIC_OVERFLOW);
    children_->live.emplace(result.handle, std::move(child));
    return result;
}

/// Consume available output within the requested byte limit.
ManagedProcessResult ManagedProcesses::readReady(std::int64_t handle,
    std::int64_t maximumBytes,
    std::int64_t timeoutMilliseconds,
    const model::CancellationToken& cancellation)
{
    if (!children_ || !validLimit(maximumBytes) || !maximumBytes || !validDuration(timeoutMilliseconds))
        return managed(Outcome::InvalidRequest);
    const auto found = children_->live.find(handle);
    if (found == children_->live.end() || found->second->read)
        return managed(Outcome::InvalidRequest);
    auto& child = *found->second;
    child.read = true;
    child.output.limit = maximumBytes;
    auto result = managed(Outcome::Failed);
    result.handle = handle;
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMilliseconds);
    for (;;) {
        if (cancellation.is_cancelled()) {
            result.outcome = Outcome::Cancelled;
            break;
        }
        if (Clock::now() >= deadline) {
            result.outcome = Outcome::TimedOut;
            break;
        }
        const auto state = child.wait(5);
        if (state == WAIT_FAILED) {
            result.systemError = GetLastError();
            break;
        }
        result.systemError = child.drain();
        if (result.systemError)
            break;
        const auto& bytes = child.output.data.bytes;
        const auto newline = bytes.find('\n');
        if (newline != std::string::npos) {
            result.line = bytes.substr(0, newline);
            result.outcome = Outcome::Ready;
            break;
        }
        if (bytes.size() == child.output.limit) {
            result.outcome = Outcome::OutputLimit;
            break;
        }
        if (state == WAIT_OBJECT_0) {
            DWORD code = 0;
            if (!GetExitCodeProcess(child.process.get(), &code)) {
                result.systemError = GetLastError();
                break;
            }
            result.exitCode = static_cast<int>(code);
            result.outcome = Outcome::Exited;
            break;
        }
    }
    result.standardError = child.diagnostic.data;
    try {
        child.background();
    } catch (const std::system_error& error) {
        result.systemError = error.code().value();
        result.outcome = Outcome::Failed;
    }
    return result;
}

ManagedProcessResult ManagedProcesses::stop(std::int64_t handle, std::int64_t grace, std::int64_t reap)
{
    if (!children_ || !model::detail::validStopTimeouts(grace, reap))
        return managed(Outcome::InvalidRequest);
    const auto found = children_->live.find(handle);
    if (found == children_->live.end())
        return managed(Outcome::InvalidRequest);
    auto& child = *found->second;
    if (child.drainer.joinable()) {
        child.drainer.request_stop();
        child.drainer.join();
    }
    auto result = managed(Outcome::Stopped);
    result.handle = handle;
    // Console-free children cannot receive Unix signals. Drain during the
    // grace interval before terminating the owned job and its descendants.
    const auto deadline = Clock::now() + std::chrono::milliseconds(grace);
    while (!child.drainError && Clock::now() < deadline) {
        child.drainError = child.drain();
        if (child.drainError)
            break;
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
        if (!QueryInformationJobObject(child.job.get(), JobObjectBasicAccountingInformation,
                                       &accounting, sizeof(accounting), nullptr)) {
            child.drainError = GetLastError();
            break;
        }
        if (!accounting.ActiveProcesses)
            break;
        std::this_thread::sleep_until(std::min(deadline, Clock::now() + 5ms));
    }
    result.cleanupError = child.finish(static_cast<DWORD>(reap));
    if (result.cleanupError) {
        result.outcome = Outcome::Failed;
        return result;
    }

    DWORD code = 0;
    if (!GetExitCodeProcess(child.process.get(), &code))
        result.cleanupError = GetLastError();
    else
        result.cleanupError = child.drainError;
    result.exitCode = static_cast<int>(code);
    result.standardError = std::move(child.diagnostic.data);
    children_->live.erase(found);
    return result;
}
}
