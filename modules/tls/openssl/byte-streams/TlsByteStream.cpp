// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/tls/TlsByteStream.hpp>

#include <algorithm>
#include <utility>

namespace pipelang::tls {
namespace {

model::ByteStreamIo convert(IoResult result, model::ByteStreamError direction) {
    using model::ByteStreamError;
    using model::ByteStreamIo;
    using model::ByteStreamStep;
    switch (result.status) {
    case Status::Success:
        return ByteStreamIo::Success({ByteStreamStep::Progress, result.bytes});
    case Status::EndOfStream:
        if (direction == ByteStreamError::ReadFailed)
            return ByteStreamIo::Success({ByteStreamStep::End, 0});
        return ByteStreamIo::Failure(direction);
    case Status::Cancelled:
        return ByteStreamIo::Cancelled(ByteStreamError::Cancelled);
    case Status::TimedOut:
        return ByteStreamIo::Failure(ByteStreamError::TimedOut);
    case Status::InvalidArgument:
        return ByteStreamIo::Failure(ByteStreamError::InvalidProgress);
    case Status::Closed:
        return ByteStreamIo::Failure(ByteStreamError::Closed);
    default:
        return ByteStreamIo::Failure(direction);
    }
}

}

TlsByteStream::TlsByteStream(std::unique_ptr<TlsStream> stream) : stream_(std::move(stream)) {}

model::ByteStreamIo TlsByteStream::readSome(std::span<std::uint8_t> buffer,
                                            const model::ByteStreamContext& context) {
    if (!stream_)
        return model::ByteStreamIo::Failure(model::ByteStreamError::Closed);
    const auto prefix = buffer.first(std::min(buffer.size(), TlsStream::MaxChunkBytes));
    return convert(stream_->read(std::as_writable_bytes(prefix), {context.deadline, context.cancellation}),
                   model::ByteStreamError::ReadFailed);
}

model::ByteStreamIo TlsByteStream::writeSome(std::span<const std::uint8_t> buffer,
                                             const model::ByteStreamContext& context) {
    if (!stream_)
        return model::ByteStreamIo::Failure(model::ByteStreamError::Closed);
    const auto prefix = buffer.first(std::min(buffer.size(), TlsStream::MaxChunkBytes));
    return convert(stream_->write(std::as_bytes(prefix), {context.deadline, context.cancellation}),
                   model::ByteStreamError::WriteFailed);
}

model::ByteStreamStatus TlsByteStream::close() noexcept {
    stream_.reset();
    return model::ByteStreamStatus::Success();
}

Status TlsByteStream::finish(const model::ByteStreamContext& context) {
    if (!stream_)
        return Status::Closed;
    const auto result = stream_->close({context.deadline, context.cancellation});
    stream_.reset();
    return result;
}

}
