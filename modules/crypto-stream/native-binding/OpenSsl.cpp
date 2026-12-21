// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_resource_v1.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

namespace {
char digestType;
using Request = pipelang_dependency_request_v1;
using Reply = pipelang_dependency_reply_v1;

bool begin(const Request& request, Reply& reply)
{
    reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (!request.cancelled(request.cancellation_context))
        return true;
    reply = {PIPELANG_DEPENDENCY_CANCELLED_V1, 0, 0};
    return false;
}

EVP_MD_CTX* context(const Request* request)
{
    return static_cast<EVP_MD_CTX*>(pipelang_dependency_borrow_v1(request, &digestType));
}
}

/// Compute the authentication tag over the supplied message using the selected key.
PIPELANG_DEFINE_DEPENDENCY_V1(mac_sha256)
{
    if (!begin(*request, *reply) || request->output_capacity != 32 || request->scalar <= 0 ||
        request->scalar > 4096 || static_cast<uint64_t>(request->scalar) > request->size)
        return;
    unsigned int length = 0;
    const auto keyLength = static_cast<int>(request->scalar);
    if (HMAC(EVP_sha256(), request->bytes, keyLength, request->bytes + keyLength,
             request->size - keyLength, request->output, &length) && length == 32)
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, length};
}

namespace {
void beginDigest(const Request* request, Reply* reply, const EVP_MD* algorithm)
{
    if (!begin(*request, *reply))
        return;
    auto* value = EVP_MD_CTX_new();
    int64_t ticket = 0;
    if (value && algorithm && EVP_DigestInit_ex(value, algorithm, nullptr) == 1 &&
        pipelang_dependency_publish_v1(request, &digestType, value,
            [](void* data) { EVP_MD_CTX_free(static_cast<EVP_MD_CTX*>(data)); }, &ticket)) {
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, ticket, 0};
    } else {
        EVP_MD_CTX_free(value);
    }
}

}

/// Allocate an incremental SHA-256 state owned by the calling application.
PIPELANG_DEFINE_DEPENDENCY_V1(digest_begin)
{
    beginDigest(request, reply, EVP_sha256());
}

// For legacy object-store checksum interoperability only. Signature and content
// verification use independent algorithms and never select this operation.
PIPELANG_DEFINE_DEPENDENCY_V1(checksum_md5_begin)
{
    beginDigest(request, reply, EVP_md5());
}

/// Feed one payload block to an active digest ticket.
PIPELANG_DEFINE_DEPENDENCY_V1(digest_update)
{
    if (!begin(*request, *reply))
        return;
    auto* value = context(request);
    if (value && EVP_DigestUpdate(value, request->bytes, request->size) == 1)
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
}

/// Finalize the selected digest and retire its ticket.
PIPELANG_DEFINE_DEPENDENCY_V1(digest_finish)
{
    if (!begin(*request, *reply))
        return;
    auto* value = context(request);
    if (!value)
        return;
    pipelang_dependency_retire_v1(request);
    unsigned int length = 0;
    const auto expected = EVP_MD_CTX_get_size(value);
    if ((expected == 16 || expected == 32) && request->output_capacity == static_cast<unsigned>(expected) &&
        EVP_DigestFinal_ex(value, request->output, &length) == 1 && length == static_cast<unsigned>(expected))
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, length};
}
