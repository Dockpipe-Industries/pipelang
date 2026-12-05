// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#ifndef PIPELANG_NATIVE_DEPENDENCY_RESOURCE_V1_H
#define PIPELANG_NATIVE_DEPENDENCY_RESOURCE_V1_H
#include "dependency_v1.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void pipelang_dependency_resource_dispose_v1(void* resource);

// Ownership moves on success. Publish at most one resource per call and return
// its ticket in reply.scalar. The runtime disposes it unless the reply commits.
// A stable provider-owned type address namespaces tickets within an invocation.
int32_t pipelang_dependency_publish_v1(const pipelang_dependency_request_v1* request,
    const void* type, void* resource, pipelang_dependency_resource_dispose_v1* dispose,
    int64_t* ticket);

// Borrow the resource named by request.scalar for this call on its calling
// thread. Retire invalidates that ticket. Disposal runs when the borrow ends.
// Unretired resources are disposed when their invocation exits.
void* pipelang_dependency_borrow_v1(const pipelang_dependency_request_v1* request, const void* type);
void pipelang_dependency_retire_v1(const pipelang_dependency_request_v1* request);

#ifdef __cplusplus
}
#endif
#endif
