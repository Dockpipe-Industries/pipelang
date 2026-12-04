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
    return readSome(buffer, Operation{context.deadline, context.cancellation, context.cancellationContext, context.cancellationProbe});
}

model::ByteStreamIo TlsByteStream::readSome(std::span<std::uint8_t> buffer, const Operation& operation) {
    IoResult result{Status::Closed};
    if (stream_) {
        const auto prefix = buffer.first(std::min(buffer.size(), TlsStream::MaxChunkBytes));
        result = stream_->read(std::as_writable_bytes(prefix), operation);
    }
    lastStatus_ = result.status;
    return convert(result, model::ByteStreamError::ReadFailed);
}

model::ByteStreamIo TlsByteStream::writeSome(std::span<const std::uint8_t> buffer,
                                             const model::ByteStreamContext& context) {
    return writeSome(buffer, Operation{context.deadline, context.cancellation, context.cancellationContext, context.cancellationProbe});
}

model::ByteStreamIo TlsByteStream::writeSome(std::span<const std::uint8_t> buffer, const Operation& operation) {
    IoResult result{Status::Closed};
    if (stream_) {
        const auto prefix = buffer.first(std::min(buffer.size(), TlsStream::MaxChunkBytes));
        result = stream_->write(std::as_bytes(prefix), operation);
    }
    lastStatus_ = result.status;
    return convert(result, model::ByteStreamError::WriteFailed);
}

model::ByteStreamStatus TlsByteStream::close() noexcept {
    stream_.reset();
    return model::ByteStreamStatus::Success();
}

Status TlsByteStream::finish(const model::ByteStreamContext& context) {
    return finish(Operation{context.deadline, context.cancellation, context.cancellationContext, context.cancellationProbe});
}

Status TlsByteStream::finish(const Operation& operation) {
    if (!stream_)
        return Status::Closed;
    const auto result = stream_->close(operation);
    stream_.reset();
    return result;
}

}
