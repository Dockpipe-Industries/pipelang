// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/byte_stream.hpp>

#include <functional>

class CheckingSink final : public pipelang::model::ByteSink {
public:
    ~CheckingSink() override { close(); }

    pipelang::model::ByteStreamIo writeSome(std::span<const std::uint8_t> offered,
                                           const pipelang::model::ByteStreamContext&) override
    {
        using namespace pipelang::model;
        if (closed_)
            return ByteStreamIo::Failure(ByteStreamError::Closed);

        ++calls;
        if (onWrite)
            onWrite(bytesWritten);
        if (invalidProgress)
            return ByteStreamIo::Success({ByteStreamStep::Progress, 0});
        if (failAfterPrefix && bytesWritten != 0)
            return ByteStreamIo::Failure(ByteStreamError::WriteFailed);
        if (blockAfterPrefix && bytesWritten != 0) {
            ++blocked;
            return ByteStreamIo::Success({ByteStreamStep::WouldBlock, 0});
        }
        if (initialBlocks > 0) {
            --initialBlocks;
            ++blocked;
            return ByteStreamIo::Success({ByteStreamStep::WouldBlock, 0});
        }

        const auto bytes = std::min(offered.size(), std::size_t{773});
        for (auto value : offered.first(bytes)) {
            const auto expected = static_cast<std::uint8_t>(((bytesWritten / 16) % 256) ^ ((bytesWritten * 37) % 256));
            if (value != expected)
                throw std::runtime_error("sink received wrong binary byte");
            ++bytesWritten;
        }
        return ByteStreamIo::Success({ByteStreamStep::Progress, bytes});
    }

    pipelang::model::ByteStreamStatus close() noexcept override
    {
        using namespace pipelang::model;
        if (closed_)
            return ByteStreamStatus::Success();
        closed_ = true;
        ++closes;
        if (failClose)
            return ByteStreamStatus::Failure(ByteStreamError::CloseFailed);
        return ByteStreamStatus::Success();
    }

    std::function<void(std::size_t)> onWrite;
    std::size_t calls = 0;
    std::size_t bytesWritten = 0;
    std::size_t blocked = 0;
    std::size_t initialBlocks = 0;
    std::size_t closes = 0;
    bool failAfterPrefix = false;
    bool blockAfterPrefix = false;
    bool invalidProgress = false;
    bool failClose = false;

private:
    bool closed_ = false;
};
