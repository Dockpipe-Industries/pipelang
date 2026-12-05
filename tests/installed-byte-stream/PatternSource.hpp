// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/byte_stream.hpp>

class PatternSource final : public pipelang::model::ByteSource {
public:
    explicit PatternSource(std::size_t length) : length_(length) {}
    ~PatternSource() override { close(); }

    pipelang::model::ByteStreamIo readSome(std::span<std::uint8_t> destination,
                                          const pipelang::model::ByteStreamContext&) override
    {
        using namespace pipelang::model;
        if (closed_)
            return ByteStreamIo::Failure(ByteStreamError::Closed);

        ++calls;
        if (fail)
            return ByteStreamIo::Failure(ByteStreamError::ReadFailed);
        if (blockOnce) {
            blockOnce = false;
            return ByteStreamIo::Success({ByteStreamStep::WouldBlock, 0});
        }
        largestOffer = std::max(largestOffer, destination.size());
        if (position_ == length_)
            return ByteStreamIo::Success({ByteStreamStep::End, 0});

        const auto bytes = std::min({destination.size(), length_ - position_, std::size_t{4079}});
        for (auto& value : destination.first(bytes)) {
            value = static_cast<std::uint8_t>((position_ >> 4) ^ (position_ * 37));
            ++position_;
        }
        return ByteStreamIo::Success({ByteStreamStep::Progress, bytes});
    }

    pipelang::model::ByteStreamStatus close() noexcept override
    {
        using namespace pipelang::model;
        if (!closed_) {
            closed_ = true;
            ++closes;
        }
        return ByteStreamStatus::Success();
    }

    std::size_t calls = 0;
    std::size_t closes = 0;
    std::size_t largestOffer = 0;
    bool fail = false;
    bool blockOnce = false;

private:
    std::size_t length_;
    std::size_t position_ = 0;
    bool closed_ = false;
};
