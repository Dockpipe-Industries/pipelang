// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/byte_stream.hpp>
#include <pipelang/tls/TlsStream.hpp>

namespace pipelang::tls {

// Projects an owned verified TLS stream onto the SDK's bounded endpoints.
class TlsByteStream final : public model::ByteSource, public model::ByteSink {
public:
    explicit TlsByteStream(std::unique_ptr<TlsStream> stream);

    model::ByteStreamIo readSome(std::span<std::uint8_t>, const model::ByteStreamContext&) override;
    model::ByteStreamIo writeSome(std::span<const std::uint8_t>, const model::ByteStreamContext&) override;
    model::ByteStreamStatus close() noexcept override;

    // Use this before releasing an endpoint that must send close_notify.
    Status finish(const model::ByteStreamContext&);

private:
    std::unique_ptr<TlsStream> stream_;
};

}
