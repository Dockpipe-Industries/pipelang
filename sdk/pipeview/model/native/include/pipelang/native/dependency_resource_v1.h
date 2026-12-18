// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#ifndef PIPELANG_NATIVE_DEPENDENCY_RESOURCE_V1_H
#define PIPELANG_NATIVE_DEPENDENCY_RESOURCE_V1_H
#include "dependency_v1.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void pipelang_dependency_resource_dispose_v1(void* resource);

// True only for the active synchronous request of a live hosted receiver
// on the thread owning its resource registry. Raw and async calls return zero.
int32_t pipelang_dependency_hosted_owner_v1(const pipelang_dependency_request_v1* request);

// Retain one provider reference per operation key until all resource disposers have
// run. Returns 1 for transferred ownership, 2 for an existing pin, 0 on error.
// The caller releases its extra reference for both 0 and 2. With null handle
// and disposer this only probes for an existing pin (2 if found, 0 otherwise).
int32_t pipelang_dependency_pin_v1(const pipelang_dependency_request_v1* request,
    const void* key, void* handle, pipelang_dependency_resource_dispose_v1* dispose);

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

enum {
    PIPELANG_DEPENDENCY_PEER_ADMITTED_V1 = 0,
    PIPELANG_DEPENDENCY_PEER_STALE_V1 = 1,
    PIPELANG_DEPENDENCY_PEER_UNAVAILABLE_V1 = 2,
    PIPELANG_DEPENDENCY_PEER_INVALID_V1 = 3
};

typedef struct pipelang_dependency_peer_v1 {
    void* resource;
    int32_t outcome;
} pipelang_dependency_peer_v1;

// Borrow at most three distinct siblings after the primary borrow. The active
// request owns every borrow through primary cleanup. Peers cannot be retired.
pipelang_dependency_peer_v1 pipelang_dependency_borrow_peer_v1(
    const pipelang_dependency_request_v1* request, const void* type, int64_t ticket);
void pipelang_dependency_retire_v1(const pipelang_dependency_request_v1* request);

#ifdef __cplusplus
}
#endif
#endif
