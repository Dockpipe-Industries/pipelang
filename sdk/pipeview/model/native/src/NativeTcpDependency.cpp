// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeTcpDependency.hpp"

#include <utility>

namespace pipelang::native_app_v19 {

thread_local NativeTcpDependency* NativeTcpDependency::active_ = nullptr;

NativeTcpDependency::NativeTcpDependency(NativeTcp& tcp, const pipelang_dependency_request_v1& request) noexcept
    : tcp_(tcp), request_(request), previous_(std::exchange(active_, this))
{
}

NativeTcpDependency::~NativeTcpDependency()
{
    active_ = previous_;
}

std::int32_t NativeTcpDependency::take(const pipelang_dependency_request_v1* request, std::int64_t ticket,
                                       std::int32_t* descriptor, std::int64_t* deadline) noexcept
{
    if (!active_ || request != &active_->request_ || !descriptor || !deadline)
        return PIPELANG_TCP_HANDOFF_INVALID_CALL_V1;

    *descriptor = -1;
    *deadline = 0;
    if (request->cancelled(request->cancellation_context))
        return PIPELANG_TCP_HANDOFF_CANCELLED_V1;

    try {
        int fd = -1;
        switch (active_->tcp_.takeConnectedStream(ticket, fd, *deadline)) {
        case TcpOutcome::Success:
            if (ticket == request->scalar)
                active_->consumedRequestTicket_ = true;
            *descriptor = fd;
            return PIPELANG_TCP_HANDOFF_SUCCESS_V1;
        case TcpOutcome::InvalidHandle:
            return PIPELANG_TCP_HANDOFF_INVALID_TICKET_V1;
        case TcpOutcome::Busy:
            return PIPELANG_TCP_HANDOFF_BUSY_V1;
        default:
            return PIPELANG_TCP_HANDOFF_UNAVAILABLE_V1;
        }
    } catch (...) {
        return PIPELANG_TCP_HANDOFF_UNAVAILABLE_V1;
    }
}

}

extern "C" std::int32_t pipelang_dependency_take_tcp_v1(const pipelang_dependency_request_v1* request,
                                                       std::int64_t ticket, std::int32_t* descriptor,
                                                       std::int64_t* deadline)
{
    return pipelang::native_app_v19::NativeTcpDependency::take(request, ticket, descriptor, deadline);
}
