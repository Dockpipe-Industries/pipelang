// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

namespace pipelang::native::checked {

// Checked dependency objects link into the application. The CRT marks its
// startup thread before main, even when the first operation runs on a worker.
// A thread-local flag cannot be inherited through a recycled thread ID.
inline thread_local bool startupThread = false;
struct StartupThreadMarker {
    /// Mark the application startup thread for checked operations.
    StartupThreadMarker() noexcept { startupThread = true; }
};
inline const StartupThreadMarker startupThreadMarker;

}
