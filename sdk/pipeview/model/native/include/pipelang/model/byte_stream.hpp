// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "byte_buffer.hpp"
#include "cancellation.hpp"

#include <chrono>
#include <cstdint>

namespace pipelang::model {

enum class ByteStreamError {
    None,
    Cancelled,
    TimedOut,
    InvalidLimits,
    InputLimit,
    InvalidProgress,
    InvalidPath,
    OpenFailed,
    NotRegular,
    ReadFailed,
    WriteFailed,
    CloseFailed,
    Closed,
    AlreadyOpen,
    Unsupported
};

struct ByteStreamContext {
    using Clock = std::chrono::steady_clock;

    Clock::time_point deadline;
    CancellationToken cancellation;
    const void* cancellationContext = nullptr;
    std::int32_t (*cancellationProbe)(const void*) = nullptr;

    ByteStreamError interruption() const noexcept;
};

enum class ByteStreamStep { Progress, End, WouldBlock };

struct ByteStreamProgress {
    ByteStreamStep step;
    std::size_t bytes;
};

using ByteStreamIo = Result<ByteStreamProgress, ByteStreamError>;
using ByteStreamStatus = Result<void, ByteStreamError>;

// One owner per endpoint. Each call borrows its span until it returns.
// Progress consumes a nonempty prefix, End is read-only, and WouldBlock
// consumes zero bytes. Expected failures and cancellation also consume zero.
class ByteSource {
public:
    virtual ~ByteSource() = default;
    virtual ByteStreamIo readSome(std::span<std::uint8_t> destination,
                                 const ByteStreamContext& context) = 0;
    virtual ByteStreamStatus close() noexcept = 0;
};

class ByteSink {
public:
    virtual ~ByteSink() = default;
    virtual ByteStreamIo writeSome(std::span<const std::uint8_t> source,
                                  const ByteStreamContext& context) = 0;
    virtual ByteStreamStatus close() noexcept = 0;
};

struct ByteTransferLimits {
    std::size_t chunkBytes;
    std::uint64_t totalBytes;
};

struct ByteTransfer {
    ByteStreamStatus status;
    std::uint64_t bytesWritten;
};

// Borrow both endpoints. The owner decides whether to close or reuse each
// endpoint, and can preserve this result if a later close also fails.
ByteTransfer transferBytes(ByteSource& source, ByteSink& sink, const ByteTransferLimits& limits,
                           const ByteStreamContext& context);

}
