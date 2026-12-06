// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/byte_stream.hpp>
#include <pipelang/tls/Status.hpp>
#include <pipelang_crypto_stream.h>

namespace pipelang::tls {

class DigestSink final : public model::ByteSink {
public:
    ~DigestSink() override { close(); }

    Status initialize(std::uint64_t limit)
    {
        if (pipelang_crypto_stream_v2_owner_create(&owner_) == 0 &&
            pipelang_crypto_stream_v2_begin(owner_, limit, &context_) == 0)
            return Status::Success;
        return Status::DigestUnavailable;
    }

    model::ByteStreamIo writeSome(std::span<const std::uint8_t> bytes,
                                  const model::ByteStreamContext&) override
    {
        if (pipelang_crypto_stream_v2_update(owner_, context_, bytes.data(), bytes.size()) != 0)
            return model::ByteStreamIo::Failure(model::ByteStreamError::WriteFailed);
        return model::ByteStreamIo::Success({model::ByteStreamStep::Progress, bytes.size()});
    }

    model::ByteStreamStatus close() noexcept override
    {
        if (owner_ != 0) {
            const auto result = pipelang_crypto_stream_v2_owner_close(owner_);
            owner_ = 0;
            if (result != 0)
                return model::ByteStreamStatus::Failure(model::ByteStreamError::WriteFailed);
        }
        return model::ByteStreamStatus::Success();
    }

    bool finish(std::span<std::uint8_t, 32> output)
    {
        std::uint64_t bytes = 0;
        return pipelang_crypto_stream_v2_finish(owner_, context_, output.data(), output.size(), &bytes) == 0;
    }

private:
    std::uint64_t owner_ = 0;
    std::uint64_t context_ = 0;
};

}
