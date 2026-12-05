// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#ifndef PIPELANG_NATIVE_TCP_HANDOFF_V1_H
#define PIPELANG_NATIVE_TCP_HANDOFF_V1_H

#include "dependency_v1.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PIPELANG_TCP_HANDOFF_SUCCESS_V1 = 0,
    PIPELANG_TCP_HANDOFF_INVALID_CALL_V1 = 1,
    PIPELANG_TCP_HANDOFF_INVALID_TICKET_V1 = 2,
    PIPELANG_TCP_HANDOFF_BUSY_V1 = 3,
    PIPELANG_TCP_HANDOFF_CANCELLED_V1 = 4,
    PIPELANG_TCP_HANDOFF_UNAVAILABLE_V1 = 5
};

// Reserved Native.Call error codes when the host cannot deliver the provider's
// reply after transferring the TCP ticket in request.scalar.
enum {
    PIPELANG_TCP_HANDOFF_REPLY_CANCELLED_V1 = -3,
    PIPELANG_TCP_HANDOFF_REPLY_INVALID_V1 = -4
};

// Only the installed dependency executing this request may consume a ticket.
// On success it owns the connected descriptor and must release it. The ticket
// becomes invalid immediately. The existing absolute monotonic deadline is
// returned in milliseconds and remains valid for the upgraded stream.
int32_t pipelang_dependency_take_tcp_v1(const pipelang_dependency_request_v1* request,
                                       int64_t ticket, int32_t* descriptor, int64_t* deadline);

#ifdef __cplusplus
}
#endif

#endif
