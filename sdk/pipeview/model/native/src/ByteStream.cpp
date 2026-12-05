// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/byte_stream.hpp>

#include <thread>

namespace pipelang::model {
namespace {

constexpr auto backpressureRetryInterval = std::chrono::milliseconds(2);

ByteStreamStatus interrupted(ByteStreamError error)
{
    if (error == ByteStreamError::Cancelled)
        return ByteStreamStatus::Cancelled(error);
    return ByteStreamStatus::Failure(error);
}

ByteStreamStatus ioFailure(const ByteStreamIo& result)
{
    if (result.is_cancelled())
        return ByteStreamStatus::Cancelled(ByteStreamError::Cancelled);
    return ByteStreamStatus::Failure(result.error());
}

bool validProgress(const ByteStreamProgress& progress, std::size_t offered, bool reading)
{
    switch (progress.step) {
    case ByteStreamStep::Progress:
        return progress.bytes > 0 && progress.bytes <= offered;
    case ByteStreamStep::WouldBlock:
        return progress.bytes == 0;
    case ByteStreamStep::End:
        return reading && progress.bytes == 0;
    }
    return false;
}

void waitToRetry(const ByteStreamContext& context)
{
    const auto retryAt = ByteStreamContext::Clock::now() + backpressureRetryInterval;
    std::this_thread::sleep_until(std::min(retryAt, context.deadline));
}

}

ByteStreamError ByteStreamContext::interruption() const noexcept
{
    if (cancellation.is_cancelled() || (cancellationProbe && cancellationProbe(cancellationContext)))
        return ByteStreamError::Cancelled;
    if (Clock::now() >= deadline)
        return ByteStreamError::TimedOut;
    return ByteStreamError::None;
}

ByteTransfer transferBytes(ByteSource& source, ByteSink& sink, const ByteTransferLimits& limits,
                           const ByteStreamContext& context)
{
    if (const auto stop = context.interruption(); stop != ByteStreamError::None)
        return {interrupted(stop), 0};
    if (limits.chunkBytes == 0 || limits.chunkBytes > maximumByteBufferBytes)
        return {ByteStreamStatus::Failure(ByteStreamError::InvalidLimits), 0};

    // The same storage handles the one-byte EOF probe at the total limit.
    const auto capacity = std::max<std::uint64_t>(1, std::min<std::uint64_t>(limits.chunkBytes, limits.totalBytes));
    std::vector<std::uint8_t> chunk(static_cast<std::size_t>(capacity));
    std::uint64_t written = 0;
    while (true) {
        if (const auto stop = context.interruption(); stop != ByteStreamError::None)
            return {interrupted(stop), written};
        const auto remaining = limits.totalBytes - written;
        const auto requested = static_cast<std::size_t>(std::min(capacity, std::max<std::uint64_t>(1, remaining)));
        const auto input = source.readSome(std::span(chunk).first(requested), context);
        if (!input.is_success())
            return {ioFailure(input), written};
        if (const auto stop = context.interruption(); stop != ByteStreamError::None)
            return {interrupted(stop), written};
        const auto progress = input.value();
        if (!validProgress(progress, requested, true))
            return {ByteStreamStatus::Failure(ByteStreamError::InvalidProgress), written};
        if (progress.step == ByteStreamStep::End)
            return {ByteStreamStatus::Success(), written};
        if (progress.step == ByteStreamStep::WouldBlock) {
            waitToRetry(context);
            continue;
        }
        if (progress.bytes > remaining)
            return {ByteStreamStatus::Failure(ByteStreamError::InputLimit), written};

        auto pending = std::span<const std::uint8_t>(chunk).first(progress.bytes);
        while (!pending.empty()) {
            if (const auto stop = context.interruption(); stop != ByteStreamError::None)
                return {interrupted(stop), written};
            const auto output = sink.writeSome(pending, context);
            if (!output.is_success())
                return {ioFailure(output), written};
            const auto accepted = output.value();
            if (!validProgress(accepted, pending.size(), false))
                return {ByteStreamStatus::Failure(ByteStreamError::InvalidProgress), written};
            if (accepted.step == ByteStreamStep::WouldBlock) {
                waitToRetry(context);
                continue;
            }
            written += accepted.bytes;
            pending = pending.subspan(accepted.bytes);
        }
    }
}

}
