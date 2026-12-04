// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#ifndef PIPELANG_NATIVE_DEPENDENCY_V1_H
#define PIPELANG_NATIVE_DEPENDENCY_V1_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PIPELANG_DEPENDENCY_SUCCESS_V1 = 1,
    PIPELANG_DEPENDENCY_FAILURE_V1 = 2,
    PIPELANG_DEPENDENCY_CANCELLED_V1 = 3
};

typedef struct pipelang_dependency_request_v1 {
    uint64_t request_size;
    uint64_t reply_size;
    int64_t scalar;
    const uint8_t* bytes;
    uint64_t size;
    uint8_t* output;
    uint64_t output_capacity;
    const void* cancellation_context;
    int32_t (*cancelled)(const void* context);
} pipelang_dependency_request_v1;

typedef struct pipelang_dependency_reply_v1 {
    int64_t outcome;
    int64_t scalar;
    uint64_t size;
} pipelang_dependency_reply_v1;

// Views, output storage and the cancellation callback are valid only between
// entry and return, on the calling thread. The provider copies data it retains,
// never throws across the C boundary and performs its cleanup before returning.
typedef void pipelang_dependency_function_v1(
    const pipelang_dependency_request_v1* request, pipelang_dependency_reply_v1* reply);
#ifdef __cplusplus
#define PIPELANG_DEPENDENCY_C_V1 extern "C"
#else
#define PIPELANG_DEPENDENCY_C_V1 extern
#endif

// A separate signature symbol prevents a raw same-name C export from being
// admitted accidentally. The declaration also checks the provider definition.
#define PIPELANG_DEFINE_DEPENDENCY_V1(operation) \
    PIPELANG_DEPENDENCY_C_V1 const uint8_t pipelang_dependency_signature_v1_##operation; \
    const uint8_t pipelang_dependency_signature_v1_##operation = 1; \
    PIPELANG_DEPENDENCY_C_V1 pipelang_dependency_function_v1 pipelang_dependency_v1_##operation; \
    void pipelang_dependency_v1_##operation( \
        const pipelang_dependency_request_v1* request, pipelang_dependency_reply_v1* reply)

#ifdef __cplusplus
}
#endif

#endif
