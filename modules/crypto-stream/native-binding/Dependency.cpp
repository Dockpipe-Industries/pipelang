// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_resource_v1.h>
#include <pipelang_crypto.h>
#include <pipelang_crypto_stream.h>

#include <cstdint>
#include <memory>
#include <new>

namespace {

constexpr std::uint64_t digestBytes = 32;
constexpr std::int64_t closed = 7;
constexpr std::int64_t providerUnavailable = 3;
constexpr std::int64_t cancelled = 11;
constexpr std::int64_t resourceLimit = 12;
constexpr std::int64_t invalidArgument = 1;
constexpr std::uint64_t maximumMessageBytes = UINT64_MAX / 8;

char streamType;

struct Stream {
    std::uint64_t owner = 0;
    std::uint64_t context = 0;

    ~Stream()
    {
        if (owner != 0)
            pipelang_crypto_stream_v2_owner_close(owner);
    }
};

void failure(pipelang_dependency_reply_v1& reply, std::int64_t status) noexcept
{
    reply = {PIPELANG_DEPENDENCY_FAILURE_V1, status, 0};
}

bool stopped(const pipelang_dependency_request_v1& request, pipelang_dependency_reply_v1& reply) noexcept
{
    if (!request.cancelled(request.cancellation_context))
        return false;

    reply = {PIPELANG_DEPENDENCY_CANCELLED_V1, cancelled, 0};
    return true;
}

Stream* borrow(const pipelang_dependency_request_v1& request, pipelang_dependency_reply_v1& reply) noexcept
{
    auto* stream = static_cast<Stream*>(pipelang_dependency_borrow_v1(&request, &streamType));
    if (!stream)
        failure(reply, closed);
    return stream;
}

}

PIPELANG_DEFINE_DEPENDENCY_V1(sha256_hash)
{
    if (request->output_capacity != digestBytes) {
        failure(*reply, invalidArgument);
        return;
    }
    if (pipelang_crypto_abi_version() != 1) {
        failure(*reply, providerUnavailable);
        return;
    }
    if (stopped(*request, *reply))
        return;

    const auto status = pipelang_crypto_v1_sha256(request->bytes, request->size, request->output, digestBytes);
    if (stopped(*request, *reply))
        return;
    if (status != 0) {
        failure(*reply, status);
        return;
    }
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, digestBytes};
}

PIPELANG_DEFINE_DEPENDENCY_V1(sha256_begin)
{
    if (request->scalar < 0 || static_cast<std::uint64_t>(request->scalar) > maximumMessageBytes ||
        request->size != 0) {
        failure(*reply, invalidArgument);
        return;
    }
    if (pipelang_crypto_stream_abi_version() != 2) {
        failure(*reply, providerUnavailable);
        return;
    }
    if (stopped(*request, *reply))
        return;

    std::unique_ptr<Stream> stream(new (std::nothrow) Stream);
    if (!stream) {
        failure(*reply, resourceLimit);
        return;
    }
    auto status = pipelang_crypto_stream_v2_owner_create(&stream->owner);
    if (status == 0)
        status = pipelang_crypto_stream_v2_begin(stream->owner, static_cast<std::uint64_t>(request->scalar), &stream->context);
    if (stopped(*request, *reply))
        return;
    if (status != 0) {
        failure(*reply, status);
        return;
    }

    std::int64_t ticket = 0;
    if (!pipelang_dependency_publish_v1(request, &streamType, stream.get(),
            [](void* resource) { delete static_cast<Stream*>(resource); }, &ticket)) {
        failure(*reply, resourceLimit);
        return;
    }
    stream.release();
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, ticket, 0};
}

PIPELANG_DEFINE_DEPENDENCY_V1(sha256_update)
{
    const auto* stream = borrow(*request, *reply);
    if (!stream)
        return;

    if (stopped(*request, *reply)) {
        pipelang_dependency_retire_v1(request);
        return;
    }
    const auto status = pipelang_crypto_stream_v2_update(stream->owner, stream->context, request->bytes, request->size);
    if (stopped(*request, *reply)) {
        pipelang_dependency_retire_v1(request);
        return;
    }
    if (status != 0) {
        pipelang_dependency_retire_v1(request);
        failure(*reply, status);
        return;
    }
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
}

PIPELANG_DEFINE_DEPENDENCY_V1(sha256_finish)
{
    const auto* stream = borrow(*request, *reply);
    if (!stream)
        return;

    pipelang_dependency_retire_v1(request);
    if (request->size != 0 || request->output_capacity != digestBytes) {
        failure(*reply, invalidArgument);
        return;
    }
    if (stopped(*request, *reply))
        return;

    std::uint64_t byteCount = 0;
    const auto status = pipelang_crypto_stream_v2_finish(stream->owner, stream->context,
        request->output, digestBytes, &byteCount);
    if (stopped(*request, *reply))
        return;
    if (status != 0) {
        failure(*reply, status);
        return;
    }
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, digestBytes};
}

PIPELANG_DEFINE_DEPENDENCY_V1(sha256_abort)
{
    if (!borrow(*request, *reply))
        return;

    pipelang_dependency_retire_v1(request);
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
}
