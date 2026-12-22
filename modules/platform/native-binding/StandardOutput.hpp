// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Included by Platform.cpp. The invocation owns cancellation and all ABI views.
#pragma once

#include <mutex>
#ifndef _WIN32
#include <csignal>
#include <pthread.h>
#endif

namespace {

#ifdef _WIN32
struct OutputWrite {
    HANDLE output;
    const char* bytes;
    DWORD size;

    static DWORD WINAPI run(void* context)
    {
        const auto& write = *static_cast<OutputWrite*>(context);
        DWORD count = 0;
        if (!WriteFile(write.output, write.bytes, write.size, &count, nullptr))
            return 0;
        return count;
    }
};

bool writeOutput(const Request& request, Reply& reply, bool diagnostic)
{
    // A redirected standard handle may be synchronous. Only the worker can
    // block in WriteFile. Copy the bytes before crossing the thread boundary.
    const std::string bytes(reinterpret_cast<const char*>(request.bytes), request.size);
    const auto handle = GetStdHandle(diagnostic ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    OutputWrite write{handle, bytes.data(), static_cast<DWORD>(bytes.size())};
    const auto worker = CreateThread(nullptr, 0, OutputWrite::run, &write, 0, nullptr);
    if (!worker)
        return false;
    bool interrupted = false;
    while (WaitForSingleObject(worker, 10) != WAIT_OBJECT_0) {
        // Repeat to cover cancellation before the worker enters WriteFile.
        interrupted = interrupted || cancelled(request, reply);
        if (interrupted)
            CancelSynchronousIo(worker);
    }
    DWORD count = 0;
    const bool complete = GetExitCodeThread(worker, &count) && count == write.size;
    CloseHandle(worker);
    return complete && !interrupted;
}
#else
// A closed pipe must fail the invocation without signalling the entire host.
class PipeSignalMask {
public:
    bool block()
    {
        sigemptyset(&signals_);
        sigaddset(&signals_, SIGPIPE);
        blocked_ = pthread_sigmask(SIG_BLOCK, &signals_, &original_) == 0;
        return blocked_;
    }

    ~PipeSignalMask()
    {
        if (!blocked_)
            return;
        sigset_t pending{};
        if (!sigismember(&original_, SIGPIPE) && sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE)) {
            int signal = 0;
            sigwait(&signals_, &signal);
        }
        pthread_sigmask(SIG_SETMASK, &original_, nullptr);
    }

private:
    sigset_t signals_{};
    sigset_t original_{};
    bool blocked_ = false;
};

bool writeOutput(const Request& request, Reply& reply, bool diagnostic)
{
    PipeSignalMask mask;
    if (!mask.block())
        return false;

    const int descriptor = diagnostic ? STDERR_FILENO : STDOUT_FILENO;
    const int flags = fcntl(descriptor, F_GETFL);
    if (flags < 0)
        return false;
    std::size_t offset = 0;
    while (offset < request.size) {
        if (cancelled(request, reply))
            return false;
        pollfd output{descriptor, POLLOUT, 0};
        const int ready = poll(&output, 1, 10);
        if (ready == 0 || (ready < 0 && errno == EINTR))
            continue;
        if (ready < 0 || !(output.revents & POLLOUT))
            return false;

        // Readiness is advisory. Another writer can fill the pipe before write.
        const bool changeFlags = !(flags & O_NONBLOCK);
        if (changeFlags && fcntl(descriptor, F_SETFL, flags | O_NONBLOCK) < 0)
            return false;
        const auto count = ::write(descriptor, request.bytes + offset, request.size - offset);
        const int error = errno;
        if (changeFlags && fcntl(descriptor, F_SETFL, flags) < 0)
            return false;
        if (count < 0 && (error == EAGAIN || error == EINTR || error == EWOULDBLOCK))
            continue;
        if (count <= 0)
            return false;
        offset += static_cast<std::size_t>(count);
    }
    return true;
}
#endif

void writeStream(const Request* request, Reply* reply, bool diagnostic)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (cancelled(*request, *reply) || !request->size || request->size > 1048576)
        return;
    try {
        static std::timed_mutex writers;
        std::unique_lock lock(writers, std::defer_lock);
        while (!lock.try_lock_for(10ms)) {
            if (cancelled(*request, *reply))
                return;
        }
        if (!cancelled(*request, *reply) && writeOutput(*request, *reply, diagnostic) && !cancelled(*request, *reply))
            *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
    } catch (...) {
        // Allocation and synchronization failures stay within the provider ABI.
    }
}
}

/// Write the supplied bytes to standard output and report a closed stream.
PIPELANG_DEFINE_DEPENDENCY_V1(write_stdout)
{
    writeStream(request, reply, false);
}

// Other platform profiles have exact, independently pinned export inventories.
#ifdef PIPELANG_APPLICATION_PROVIDER
/// Write the supplied bytes to standard error using the same cancellation contract.
PIPELANG_DEFINE_DEPENDENCY_V1(write_stderr)
{
    writeStream(request, reply, true);
}
#endif
