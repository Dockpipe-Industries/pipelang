// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/tcp_handoff_v1.h>

#include <chrono>
#include <thread>
#include <pipelang/native/SocketPlatform.hpp>

PIPELANG_DEFINE_DEPENDENCY_V1(tls_witness_cancelled_reply)
{
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    std::int32_t descriptor = -1;
    std::int64_t deadline = 0;
    if (pipelang_dependency_take_tcp_v1(request, request->scalar, &descriptor, &deadline) !=
        PIPELANG_TCP_HANDOFF_SUCCESS_V1) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
        return;
    }

    const auto end = Clock::time_point(std::chrono::milliseconds(deadline));
    bool cancelled = request->cancelled(request->cancellation_context);
    while (!cancelled && Clock::now() < end) {
        std::this_thread::sleep_for(5ms);
        cancelled = request->cancelled(request->cancellation_context);
    }
    pipelang::sockets::closeStream(descriptor);
    if (!cancelled) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 2, 0};
        return;
    }
    // Deliberately return a successful reply after taking ownership. The host
    // must suppress the reply and still tell the caller that the ticket is gone.
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
}
