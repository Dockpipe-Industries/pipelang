// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/byte_buffer.hpp>
#include <pipelang/model/cancellation.hpp>
#include <pipelang/native/detail/NativeDependencyResources.hpp>
#include <array>
#include <span>

extern "C" {
extern pipelang_dependency_function_v1 pipelang_dependency_v1_sha256_begin;
extern pipelang_dependency_function_v1 pipelang_dependency_v1_sha256_update;
extern pipelang_dependency_function_v1 pipelang_dependency_v1_sha256_finish;
extern pipelang_dependency_function_v1 pipelang_dependency_v1_sha256_abort;
}

namespace pipelang::io::detail {

/// FileAdapter serializes operations. The SDK retains the provider state,
/// retires failed or finished tickets and drains remaining resources on close.
class SdkDigest final {
    using Token = model::CancellationToken;
    template<class Value>
    using Result = model::Result<Value, std::int64_t>;
    struct Digest {
        std::int64_t byteCount;
        std::string lowercaseHex;
    };

    native_app_v19::NativeDependencyResources resources_;
    std::int64_t accepted_ = 0;

    pipelang_dependency_reply_v1 invoke(pipelang_dependency_function_v1 operation,
        std::int64_t scalar,
        const Token& token,
        std::span<const std::uint8_t> input = {},
        std::span<std::uint8_t> output = {})
    {
        pipelang_dependency_reply_v1 reply{};
        pipelang_dependency_request_v1 request{sizeof(request), sizeof(reply), scalar,
            input.data(), input.size(), output.data(), output.size(), &token,
            [](const void* value) -> std::int32_t {
                return static_cast<const Token*>(value)->is_cancelled();
            }};
        native_app_v19::NativeDependencyResources::Call call(resources_, request);
        operation(&request, &reply);
        if (reply.outcome == PIPELANG_DEPENDENCY_SUCCESS_V1)
            call.commit(reply.scalar);
        return reply;
    }

public:
    Result<std::int64_t> BeginSha256(std::int64_t maximum)
    {
        accepted_ = 0;
        const auto reply = invoke(pipelang_dependency_v1_sha256_begin, maximum, {});
        if (reply.outcome != PIPELANG_DEPENDENCY_SUCCESS_V1 || reply.scalar <= 0)
            return Result<std::int64_t>::Failure(reply.scalar);
        return Result<std::int64_t>::Success(reply.scalar);
    }

    Result<void> UpdateSha256(std::int64_t ticket, const model::ByteBuffer& bytes, const Token& token)
    {
        auto reply = invoke(pipelang_dependency_v1_sha256_update, ticket, token, bytes.values());
        if (reply.outcome == PIPELANG_DEPENDENCY_CANCELLED_V1)
            return Result<void>::Cancelled();
        if (reply.outcome != PIPELANG_DEPENDENCY_SUCCESS_V1)
            return Result<void>::Failure(reply.scalar);
        accepted_ += bytes.length();
        return Result<void>::Success();
    }

    Result<Digest> FinishSha256(std::int64_t ticket, const Token& token)
    {
        std::array<std::uint8_t, 32> bytes{};
        auto reply = invoke(pipelang_dependency_v1_sha256_finish, ticket, token, {}, bytes);
        if (reply.outcome == PIPELANG_DEPENDENCY_CANCELLED_V1)
            return Result<Digest>::Cancelled();
        if (reply.outcome != PIPELANG_DEPENDENCY_SUCCESS_V1 || reply.size != bytes.size())
            return Result<Digest>::Failure(reply.scalar);

        constexpr char alphabet[] = "0123456789abcdef";
        Digest result{accepted_, {}};
        result.lowercaseHex.reserve(64);
        for (auto byte : bytes) {
            result.lowercaseHex.push_back(alphabet[byte >> 4]);
            result.lowercaseHex.push_back(alphabet[byte & 15]);
        }
        return Result<Digest>::Success(std::move(result));
    }

    Result<void> CloseSha256(std::int64_t ticket)
    {
        if (!resources_.contains(ticket))
            return Result<void>::Success();
        auto reply = invoke(pipelang_dependency_v1_sha256_abort, ticket, {});
        if (reply.outcome != PIPELANG_DEPENDENCY_SUCCESS_V1)
            return Result<void>::Failure(reply.scalar);
        return Result<void>::Success();
    }
};

}
