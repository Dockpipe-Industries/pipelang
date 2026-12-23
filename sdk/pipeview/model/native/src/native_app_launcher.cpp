// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "native_app_execution.hpp"
#include "NativeSourceTrace.hpp"

#include <pipelang/model/extended_collections.hpp>
#include <pipelang/model/native_host_value.hpp>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef __linux__
#include <cerrno>
#include <condition_variable>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#else
#include <signal.h>
#endif

namespace {

using namespace pipelang::model;
using namespace pipelang::native_app_v19;
using Completion = Result<void>;

// Process lifetime storage remains valid even for a handler already in flight
// during restoration. Only the watcher touches the cancellation source.
static_assert(std::atomic<bool>::is_always_lock_free);
std::atomic<bool> shutdownRequested{false};

#ifdef _WIN32
BOOL WINAPI requestShutdown(DWORD event) noexcept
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
            throw ExecutionFailure("unable to install console shutdown handler");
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

extern "C" void requestShutdown(int) noexcept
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
            throw ExecutionFailure("unable to install process shutdown handler");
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

// Keep the token alive until the watcher has stopped, including on exceptions.
// The process handler never enters the task runtime or waits for cleanup.
class ShutdownWatcher {
public:
    explicit ShutdownWatcher(const CancellationSource& body)
        : worker_([this, &body] {
            while (!finished_.load(std::memory_order_relaxed)) {
                if (shutdownRequested.load(std::memory_order_relaxed)) {
                    body.cancel();
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        })
    {
    }

    ShutdownWatcher(const ShutdownWatcher&) = delete;
    ShutdownWatcher& operator=(const ShutdownWatcher&) = delete;

    ~ShutdownWatcher()
    {
        finished_.store(true, std::memory_order_relaxed);
        worker_.join();
    }

private:
    std::atomic<bool> finished_{false};
    std::thread worker_;
};

enum class StartMode {
    Normal, Cancel, RequireSuspension, RequireTwoSuspensions, CancelAfterSuspension, CancelAfterSecond,
    CancelBodyAfterSuspension, CancelCleanupAfterSecond
};

bool takesProcessArguments(const AsyncFunction& entry)
{
    return (entry.cancellationArguments & processArgumentsCapability) != 0;
}

bool takesIntegerArgument(const AsyncFunction& entry)
{
    return entry.argumentCount != 0 && !takesProcessArguments(entry) && (cancellationArgumentMask(entry) & 1) == 0;
}

template<class ReadArgument>
HostedValue collectProcessArguments(int argc, const ReadArgument& readArgument)
{
    const auto count = argc > 0 ? static_cast<std::size_t>(argc - 1) : 0;
    if (count > maximumListElements)
        throw ExecutionFailure("native process arguments exceed the collection element limit");

    std::vector<HostedValue> values;
    values.reserve(count);
    std::size_t bytes = sizeof(Array<std::string>);
    for (int index = 1; index < argc; ++index) {
        auto text = readArgument(index);
        validateText(text);
        bytes = boundedOwnedSum(bytes, ownedBytes(text), maximumListBytes);
        if (bytes > maximumListBytes)
            throw ExecutionFailure("native process arguments exceed the collection byte limit");
        values.push_back(HostedValue::fromText(std::move(text)));
    }
    return HostedValue::fromList("Array<string>", std::move(values));
}

#ifdef _WIN32
std::string processArgumentText(std::wstring_view argument)
{
    if (argument.empty())
        return {};

    const auto length = static_cast<int>(argument.size());
    const auto required = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argument.data(), length, nullptr, 0,
                                              nullptr, nullptr);
    if (required == 0)
        throw ExecutionFailure("native process argument is not valid Unicode");

    std::string text(static_cast<std::size_t>(required), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argument.data(), length, text.data(), required,
                            nullptr, nullptr) != required)
        throw ExecutionFailure("native process argument could not be converted to UTF-8");
    return text;
}
#endif

HostedValue processArguments(int argc, char** argv)
{
#ifdef _WIN32
    (void)argc;
    (void)argv;
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> wideArguments(
        CommandLineToArgvW(GetCommandLineW(), &count), &LocalFree);
    if (!wideArguments)
        throw ExecutionFailure("native process could not read its Unicode command line");
    return collectProcessArguments(count, [&](int index) {
        return processArgumentText(wideArguments.get()[index]);
    });
#else
    return collectProcessArguments(argc, [&](int index) {
        return std::string(argv[index]);
    });
#endif
}

Completion run(std::int64_t input, const HostedValue* commandLine, StartMode mode,
               std::int64_t* output, SourceTrace* trace, std::optional<int> bodyCancellationFd,
               std::chrono::milliseconds cancellationDelay, TaskOptions taskOptions)
{
    const auto& entry = pipelang_native_v19_entry;
    const bool takesInteger = takesIntegerArgument(entry);
    const bool takesArguments = takesProcessArguments(entry);
    const std::size_t firstToken = takesInteger || takesArguments ? 1 : 0;
    if (entry.argumentCount < firstToken || entry.argumentCount > firstToken + 2)
        throw ExecutionFailure("native launcher received an invalid argument count");

    const auto tokenCount = entry.argumentCount - firstToken;
    const auto expectedTokens = ((std::uint64_t{1} << tokenCount) - 1) << firstToken;
    if (entry.resultWords != resultHeaderWords + (output ? 1 : 0) ||
        cancellationArgumentMask(entry) != expectedTokens || takesArguments != (commandLine != nullptr))
        throw ExecutionFailure("native launcher received an invalid entry signature");

    std::optional<CancellationSource> body;
    std::optional<CancellationSource> cleanup;
    CancellationToken bodyToken;
    CancellationToken cleanupToken;
    if (tokenCount >= 1) {
        body.emplace();
        bodyToken = body->token();
    }
    if (tokenCount == 2) {
        cleanup.emplace();
        cleanupToken = cleanup->token();
    }
    if ((mode == StartMode::CancelBodyAfterSuspension && !body) ||
        (mode == StartMode::CancelCleanupAfterSecond && !cleanup))
        throw ExecutionFailure("native launcher entry has no corresponding explicit cancellation token");

    if ((bodyCancellationFd || cancellationDelay.count() != 0) && !body)
        throw ExecutionFailure("native launcher entry has no explicit body cancellation token");

    std::optional<ShutdownWatcher> shutdownWatcher;
    if ((entry.cancellationArguments & processEntryCapability) != 0)
        shutdownWatcher.emplace(*body);

#ifdef __linux__
    std::mutex timerMutex;
    std::condition_variable_any timerCondition;
    std::jthread cancellationWatcher;
    if (!shutdownWatcher && cancellationDelay.count() != 0) {
        cancellationWatcher = std::jthread([&](std::stop_token stop) {
            std::unique_lock lock(timerMutex);
            timerCondition.wait_for(lock, stop, cancellationDelay, [] { return false; });
            if (!stop.stop_requested())
                body->cancel();
        });
    } else if (!shutdownWatcher && bodyCancellationFd) {
        cancellationWatcher = std::jthread([fd = *bodyCancellationFd, &body](std::stop_token stop) {
            pollfd trigger{fd, POLLIN, 0};
            while (!stop.stop_requested()) {
                // Poll in bounded intervals so teardown can join an unsignalled watcher.
                const int ready = ::poll(&trigger, 1, 20);
                if (ready < 0 && errno == EINTR)
                    continue;
                if (ready == 0)
                    continue;
                if (ready > 0 && (trigger.revents & POLLIN) != 0 && !stop.stop_requested())
                    body->cancel();
                return;
            }
        });
    }
#endif

    const CancellationSource caller;
    if (mode == StartMode::Cancel)
        caller.cancel();

    std::array<Argument, 3> arguments{};
    if (takesInteger)
        arguments.front().integer = input;
    if (body)
        arguments[firstToken].cancellation = &bodyToken;
    if (cleanup)
        arguments[firstToken + 1].cancellation = &cleanupToken;
    if (commandLine)
        arguments.front().cancellation = commandLine;
    std::uint64_t waits = 0;
    TaskScope scope(taskOptions);
    const auto project = [](void* destination, const std::uint64_t* payload, const NativeLists&) {
        if (destination)
            std::memcpy(destination, payload, sizeof(std::int64_t));
    };
    const auto task = scope.start<Completion>([&](CancellationToken taskCancellation) {
        return runNative(scope, entry, nullptr, arguments.data(),
                         CancellationToken::combine(caller.token(), std::move(taskCancellation)), waits,
                         project, output, {}, nullptr, {}, trace);
    });

    const bool requiresTwoSuspensions = mode == StartMode::RequireTwoSuspensions || mode == StartMode::CancelAfterSecond ||
        mode == StartMode::CancelCleanupAfterSecond;
    const bool requiresSuspension = mode == StartMode::RequireSuspension || requiresTwoSuspensions ||
        mode == StartMode::CancelAfterSuspension || mode == StartMode::CancelBodyAfterSuspension;
    if (requiresSuspension && (task.completed() || waits == 0))
        throw ExecutionFailure("native task did not suspend");
    if (mode == StartMode::CancelAfterSuspension)
        task.cancel();
    if (mode == StartMode::CancelBodyAfterSuspension)
        body->cancel();

    const auto firstObservedWait = waits;
    bool observedSecondWait = false;
    while (!task.completed()) {
        scope.poll();
        if (!task.completed()) {
            if (waits != firstObservedWait && !observedSecondWait) {
                observedSecondWait = true;
                if (mode == StartMode::CancelAfterSecond)
                    task.cancel();
                if (mode == StartMode::CancelCleanupAfterSecond)
                    cleanup->cancel();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    if (requiresTwoSuspensions && !observedSecondWait)
        throw ExecutionFailure("native task did not suspend twice");
    return task.result();
}

void printSourceTrace(const SourceTrace& trace)
{
    for (const auto& frame : trace.frames())
        std::cerr << "  at " << frame.function << " (" << frame.file << ':' << frame.line << ")\n";
}

}

int main(int argc, char** argv)
{
    const auto& entry = pipelang_native_v19_entry;
    const bool processEntry = (entry.cancellationArguments & processEntryCapability) != 0;
    const bool takesInteger = takesIntegerArgument(entry);
    const bool takesArguments = takesProcessArguments(entry);
    const bool hasSourceTrace = (entry.cancellationArguments & sourceTraceCapability) != 0;
    const int required = takesInteger ? 2 : 1;
    StartMode mode = StartMode::Normal;
    std::optional<int> bodyCancellationFd;
    std::chrono::milliseconds cancellationDelay{};
    TaskOptions taskOptions;
    const auto setSteps = [&](std::string_view argument) {
        constexpr std::size_t maximumLauncherSteps = 33554432;
        auto& steps = taskOptions.evaluationStepsPerSegment;
        const auto end = argument.data() + argument.size();
        const auto parsed = std::from_chars(argument.data(), end, steps);
        if (parsed.ec != std::errc{} || parsed.ptr != end || steps == 0 || steps > maximumLauncherSteps) {
            std::cerr << "expected between 1 and 33554432 evaluation steps per segment\n";
            return false;
        }
        return true;
    };
    // Argument-taking programs own every argv entry, including option-like values.
    if (takesArguments) {
        if (const auto* requested = std::getenv("PIPELANG_APPLICATION_STEPS"); requested && !setSteps(requested))
            return 64;
    }
    bool explicitBudget = false;
    std::vector<char*> forwardedArguments;
    if (!takesArguments) {
        bool selectedByteGraph = false;
        forwardedArguments.reserve(static_cast<std::size_t>(argc));
        for (int index = 0; index < argc; ++index) {
            const std::string_view option(argv[index]);
            constexpr std::string_view prefix = "--byte-graph-bytes=";
            if (index < required || !option.starts_with(prefix)) {
                forwardedArguments.push_back(argv[index]);
                continue;
            }
            const auto text = option.substr(prefix.size());
            std::size_t bytes = 0;
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), bytes);
            if (selectedByteGraph || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()
                || bytes == 0 || bytes > ByteGraphBudget::maximumReservationBytes) {
                std::cerr << "expected between 1 and 536870912 byte graph bytes\n";
                return 64;
            }
            taskOptions.byteGraphBytes = bytes;
            selectedByteGraph = true;
        }
        argc = static_cast<int>(forwardedArguments.size());
        argv = forwardedArguments.data();
    }
    bool showSourceTrace = takesArguments && hasSourceTrace;
    if (!takesArguments && argc == required + 1) {
        const std::string_view option(argv[required]);
        if (option == "--cancel")
            mode = StartMode::Cancel;
        else if (option == "--require-suspension")
            mode = StartMode::RequireSuspension;
        else if (option == "--require-two-suspensions")
            mode = StartMode::RequireTwoSuspensions;
        else if (option == "--cancel-after-suspension")
            mode = StartMode::CancelAfterSuspension;
        else if (option == "--cancel-after-second-suspension")
            mode = StartMode::CancelAfterSecond;
        else if (option == "--cancel-body-after-suspension")
            mode = StartMode::CancelBodyAfterSuspension;
        else if (option == "--cancel-cleanup-after-second-suspension")
            mode = StartMode::CancelCleanupAfterSecond;
#ifdef __linux__
        else if (option.starts_with("--cancel-body-after-ms=")) {
            constexpr std::string_view prefix = "--cancel-body-after-ms=";
            const auto delay = option.substr(prefix.size());
            std::int64_t milliseconds = 0;
            const auto parsed = std::from_chars(delay.data(), delay.data() + delay.size(), milliseconds);
            if (parsed.ec != std::errc{} || parsed.ptr != delay.data() + delay.size() ||
                milliseconds < 1 || milliseconds > 60000) {
                std::cerr << "expected a body cancellation delay between 1 and 60000 ms\n";
                return 64;
            }
            cancellationDelay = std::chrono::milliseconds(milliseconds);
        }
        else if (option.starts_with("--cancel-body-on-readable-fd=")) {
            constexpr std::string_view prefix = "--cancel-body-on-readable-fd=";
            const auto argument = option.substr(prefix.size());
            int fd = -1;
            const auto parsed = std::from_chars(argument.data(), argument.data() + argument.size(), fd);
            if (parsed.ec != std::errc{} || parsed.ptr != argument.data() + argument.size() ||
                fd < 3 || ::fcntl(fd, F_GETFD) < 0) {
                std::cerr << "expected an open body cancellation descriptor of 3 or higher\n";
                return 64;
            }
            bodyCancellationFd = fd;
        }
#endif
        else if (option.starts_with("--evaluation-steps-per-segment=")) {
            constexpr std::string_view prefix = "--evaluation-steps-per-segment=";
            if (!setSteps(option.substr(prefix.size())))
                return 64;
            explicitBudget = true;
        }
        else if (option == "--source-trace")
            showSourceTrace = true;
    }
    if (!takesArguments && argc != required && mode == StartMode::Normal && !showSourceTrace &&
        !bodyCancellationFd && !explicitBudget && cancellationDelay.count() == 0) {
        std::cerr << "usage: app" << (takesInteger ? " INTEGER" : "")
                  << " [--cancel|--require-suspension|--require-two-suspensions"
                     "|--cancel-after-suspension|--cancel-after-second-suspension|--cancel-body-after-suspension"
                     "|--cancel-cleanup-after-second-suspension"
#ifdef __linux__
                     "|--cancel-body-after-ms=MS|--cancel-body-on-readable-fd=FD"
#endif
                     "|--evaluation-steps-per-segment=COUNT|--byte-graph-bytes=COUNT|--source-trace]\n";
        return 64;
    }
    if (showSourceTrace && !hasSourceTrace) {
        std::cerr << "source trace metadata is unavailable. Recompile with --source-trace\n";
        return 64;
    }

    std::int64_t input = 0;
    if (takesInteger) {
        const std::string_view argument(argv[1]);
        const auto parsed = std::from_chars(argument.data(), argument.data() + argument.size(), input);
        if (parsed.ec != std::errc{} || parsed.ptr != argument.data() + argument.size()) {
            std::cerr << "expected a signed 64-bit integer\n";
            return 64;
        }
    }

    std::optional<SourceTrace> trace;
    if (showSourceTrace)
        trace.emplace();
    try {
#ifdef _WIN32
        std::optional<ConsoleShutdownHandler> console;
#else
        std::optional<ShutdownHandler> interrupt;
        std::optional<ShutdownHandler> terminate;
#endif
        if (processEntry) {
            if (!takesArguments || entry.argumentCount != 2 || cancellationArgumentMask(entry) != 2 ||
                entry.resultWords != resultHeaderWords + 1)
                throw ExecutionFailure("invalid native process entry");

            shutdownRequested.store(false, std::memory_order_relaxed);
#ifdef _WIN32
            console.emplace();
            if (_fileno(stderr) >= 0 && _setmode(_fileno(stderr), _O_BINARY) == -1)
                throw ExecutionFailure("unable to select binary standard error");
#else
            interrupt.emplace(SIGINT);
            terminate.emplace(SIGTERM);
#endif
        }

        std::optional<HostedValue> arguments;
        if (takesArguments)
            arguments.emplace(processArguments(argc, argv));
        std::int64_t value = 0;
        const bool hasValue = entry.resultWords == resultHeaderWords + 1;
        const auto result = run(input, arguments ? &*arguments : nullptr, mode, hasValue ? &value : nullptr,
                                trace ? &*trace : nullptr, bodyCancellationFd, cancellationDelay, taskOptions);
        if (result.is_success()) {
            if (processEntry) {
                if (value < 0 || value > 255)
                    throw ExecutionFailure("process exit status must be between 0 and 255");
                return static_cast<int>(value);
            }
            if (hasValue)
                std::cout << value << '\n';
            return 0;
        }

        std::cerr << result.error() << '\n';
        if (trace)
            printSourceTrace(*trace);
        return result.is_cancelled() ? 2 : 1;
    } catch (const std::exception& error) {
        std::cerr << safeErrorMessage(error) << '\n';
        if (trace)
            printSourceTrace(*trace);
        return 1;
    }
}
