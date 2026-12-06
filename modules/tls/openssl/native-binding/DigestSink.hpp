// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/byte_stream.hpp>
#include <pipelang/tls/Status.hpp>

#include <array>
#include <memory>
#include <openssl/evp.h>

namespace pipelang::tls {

class DigestSink final : public model::ByteSink {
public:
    DigestSink() : digest_(EVP_MD_CTX_new(), EVP_MD_CTX_free) {}

    Status initialize(std::uint64_t)
    {
        if (digest_ && EVP_DigestInit_ex(digest_.get(), EVP_sha256(), nullptr) == 1)
            return Status::Success;
        return Status::TransportFailed;
    }

    model::ByteStreamIo writeSome(std::span<const std::uint8_t> bytes,
                                   const model::ByteStreamContext&) override
    {
        if (EVP_DigestUpdate(digest_.get(), bytes.data(), bytes.size()) != 1)
            return model::ByteStreamIo::Failure(model::ByteStreamError::WriteFailed);
        return model::ByteStreamIo::Success({model::ByteStreamStep::Progress, bytes.size()});
    }

    model::ByteStreamStatus close() noexcept override
    {
        digest_.reset();
        return model::ByteStreamStatus::Success();
    }

    bool finish(std::span<std::uint8_t, 32> output)
    {
        unsigned int length = 0;
        return EVP_DigestFinal_ex(digest_.get(), output.data(), &length) == 1 && length == output.size();
    }

private:
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> digest_;
};

}
