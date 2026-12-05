// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NativeProcess.hpp"

#include <memory>

namespace pipelang::native_app_v19 {

enum class ManagedProcessOutcome : std::int64_t {
    Started, Ready, Stopped, Exited, Signalled, TimedOut, OutputLimit, Cancelled,
    InvalidRequest, LaunchFailed, Failed, Unsupported, ReapDeferred
};

struct ManagedProcessResult {
    ManagedProcessOutcome outcome;
    std::int64_t handle = 0;
    int exitCode = 0;
    int signal = 0;
    int systemError = 0;
    int cleanupError = 0;
    std::string line;
    ProcessCapture standardError;
};

// Handles are valid in the owning native frame only. Destruction is the
// emergency cleanup path when source control flow skips explicit Stop.
class ManagedProcesses {
public:
    ManagedProcesses();
    ~ManagedProcesses();
    ManagedProcessResult start(std::string_view executable, std::span<const std::string_view> arguments,
                               std::string_view directory, std::span<const std::string_view> environment,
                               std::int64_t stderrLimit, const model::CancellationToken& cancellation);
    ManagedProcessResult readReady(std::int64_t handle, std::int64_t maximumBytes, std::int64_t timeoutMilliseconds,
                                   const model::CancellationToken& cancellation);
    ManagedProcessResult stop(std::int64_t handle, std::int64_t graceMilliseconds, std::int64_t reapMilliseconds);

private:
    struct Children;
    std::unique_ptr<Children> children_;
};

}
