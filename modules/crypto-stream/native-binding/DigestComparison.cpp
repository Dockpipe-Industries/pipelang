// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_v1.h>
#include <openssl/crypto.h>

#include <cstddef>

/// Compare two consecutive 256-bit digests without exposing the first differing byte.
PIPELANG_DEFINE_DEPENDENCY_V1(digest_equal_256)
{
    constexpr std::size_t digestBytes = 32;
    if (!request || !reply || request->request_size != sizeof(*request) || request->reply_size != sizeof(*reply))
        return;

    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (!request->bytes || request->size != 2 * digestBytes || request->scalar != 0 ||
        request->output_capacity != 0 || !request->cancelled)
        return;

    if (request->cancelled(request->cancellation_context)) {
        *reply = {PIPELANG_DEPENDENCY_CANCELLED_V1, 0, 0};
        return;
    }

    const auto* left = request->bytes;
    const auto* right = left + digestBytes;
    const bool equal = CRYPTO_memcmp(left, right, digestBytes) == 0;
    if (request->cancelled(request->cancellation_context)) {
        *reply = {PIPELANG_DEPENDENCY_CANCELLED_V1, 0, 0};
        return;
    }

    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, equal ? 1 : 0, 0};
}
