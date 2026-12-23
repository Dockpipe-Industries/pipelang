// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/task.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace pipelang::native_app_v19 {

enum class ProcessOutcome : std::int64_t {
    Exited, LaunchFailed, TimedOut, Cancelled, Signalled, InvalidRequest, Failed, Unsupported
};

inline constexpr std::size_t maximumProcessArguments = 1024;

struct ProcessCapture {
    std::string bytes;
    bool truncated = false;
};

struct ProcessResult {
    ProcessOutcome outcome = ProcessOutcome::LaunchFailed;
    int exitCode = 0;
    int signal = 0;
    int systemError = 0;
    int cleanupError = 0;
    ProcessCapture standardOutput;
    ProcessCapture standardError;
};

ProcessResult runProcess(std::string_view executable, std::span<const std::string_view> arguments,
                         std::string_view directory, std::int64_t timeoutMilliseconds,
                         std::int64_t stdoutLimit, std::int64_t stderrLimit,
                         const model::CancellationToken& cancellation);

#ifdef _WIN32
/// Launch with exactly the supplied environment and the caller's cancellation probe.
ProcessResult runIsolatedProcess(std::string_view executable,
    std::span<const std::string_view> arguments,
    std::string_view directory,
    std::span<const std::string_view> environment,
    std::int64_t timeoutMilliseconds,
    std::int64_t stdoutLimit,
    std::int64_t stderrLimit,
    const std::function<bool()>& cancelled);
#endif

}
