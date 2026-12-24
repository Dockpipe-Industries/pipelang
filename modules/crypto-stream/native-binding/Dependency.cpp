// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_resource_v1.h>

#include <cstdint>
#include <memory>
#include <new>

#ifdef PIPELANG_SDK_CRYPTO
#include <atomic>
#define MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS
#include <mbedtls/private/sha256.h>
#else
#include <pipelang_crypto.h>
#include <pipelang_crypto_stream.h>
#endif

namespace {

constexpr std::uint64_t digestBytes = 32;
constexpr std::int64_t closed = 7;
constexpr std::int64_t providerUnavailable = 3;
constexpr std::int64_t cancelled = 11;
constexpr std::int64_t resourceLimit = 12;
constexpr std::int64_t invalidArgument = 1;
constexpr std::uint64_t maximumMessageBytes = UINT64_MAX / 8;

char streamType;

#ifdef PIPELANG_SDK_CRYPTO
#include "SdkStream.hpp"
#else
#include "RustStream.hpp"
#endif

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
    if (!Stream::hashAvailable()) {
        failure(*reply, providerUnavailable);
        return;
    }
    if (stopped(*request, *reply))
        return;

    const auto status = Stream::hash(*request);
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
    if (!Stream::streamAvailable()) {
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
    const auto status = stream->begin(static_cast<std::uint64_t>(request->scalar));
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
    auto* stream = borrow(*request, *reply);
    if (!stream)
        return;

    if (stopped(*request, *reply)) {
        pipelang_dependency_retire_v1(request);
        return;
    }
    const auto status = stream->update(*request);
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
    auto* stream = borrow(*request, *reply);
    if (!stream)
        return;

    pipelang_dependency_retire_v1(request);
    if (request->size != 0 || request->output_capacity != digestBytes) {
        failure(*reply, invalidArgument);
        return;
    }
    if (stopped(*request, *reply))
        return;

    const auto status = stream->finish(request->output);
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
