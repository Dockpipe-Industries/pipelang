// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/crypto/StreamAdapter.hpp>
#include <iostream>
#include <string>

namespace {
using Bytes = pipelang::model::ByteBuffer;
using Token = pipelang::model::CancellationToken;
struct Failure {
    std::string code;
};
struct Digest {
    std::int64_t byteCount = 0;
    std::string lowercaseHex;
};
template<class Value>
using Result = pipelang::model::Result<Value, Failure>;

struct Streams {
    virtual ~Streams() = default;
    virtual Result<std::int64_t> BeginSha256(std::int64_t) = 0;
    virtual Result<void> UpdateSha256(std::int64_t, Bytes, Token) = 0;
    virtual Result<Digest> FinishSha256(std::int64_t, Token) = 0;
    virtual Result<void> CloseSha256(std::int64_t) = 0;
};
}

int main()
{
    pipelang::crypto::StreamAdapter<Streams, Failure, Digest> streams;
    pipelang::model::CancellationSource stop;
    stop.cancel();
    const auto first = Bytes::FromUtf8("a");
    for (int iteration = 0; iteration < 32; ++iteration) {
        const auto context = streams.BeginSha256(3);
        if (!context.is_success() ||
            !streams.UpdateSha256(context.value(), first, stop.token()).is_cancelled() ||
            !streams.CloseSha256(context.value()).is_success())
            return 1;
    }
    const auto context = streams.BeginSha256(3);
    if (!context.is_success())
        return 2;
    const auto handle = context.value();
    if (!streams.UpdateSha256(handle, first, {}).is_success() ||
        !streams.UpdateSha256(handle, Bytes::FromUtf8("bc"), {}).is_success())
        return 3;
    const auto digest = streams.FinishSha256(handle, {});
    if (!digest.is_success() || digest.value().byteCount != 3 ||
        digest.value().lowercaseHex != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")
        return 4;
    if (!streams.CloseSha256(handle).is_success() || !streams.CloseSha256(handle).is_success())
        return 5;
    std::cout << "CryptoStream known answer, cancellation, reuse and cleanup passed\n";
}
