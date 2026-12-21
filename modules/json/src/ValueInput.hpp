// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/json/Reader.hpp>

namespace pipelang::json::detail {
// A completed tree numbers values in wire preorder. Locate a single value
// on demand without increasing the retained size of every parsed node.
class ValueInput {
public:
    ValueInput(std::span<const std::uint8_t> bytes, const std::function<bool()>& cancelled)
        : bytes_(bytes), cancelled_(cancelled) {}

    std::span<const std::uint8_t> locate(std::size_t ordinal) {
        std::size_t next = 0;
        while (position_ < bytes_.size()) {
            const auto symbol = bytes_[position_];
            if (separator(symbol) || symbol == '}' || symbol == ']') {
                advance();
                continue;
            }

            const auto start = position_;
            if (symbol == '"') {
                skipString();
                const auto end = position_;
                while (position_ < bytes_.size() && whitespace(bytes_[position_]))
                    advance();
                if (position_ < bytes_.size() && bytes_[position_] == ':')
                    continue;
                if (next++ == ordinal)
                    return bytes_.subspan(start, end - start);
                continue;
            }

            if (symbol == '{' || symbol == '[') {
                if (next++ != ordinal) {
                    advance();
                    continue;
                }
                skipContainer();
                return bytes_.subspan(start, position_ - start);
            }

            while (position_ < bytes_.size() && !separator(bytes_[position_]) &&
                   bytes_[position_] != '}' && bytes_[position_] != ']')
                advance();
            if (next++ == ordinal)
                return bytes_.subspan(start, position_ - start);
        }
        throw ReadFailure("json.node");
    }

private:
    static bool whitespace(std::uint8_t byte) {
        return byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n';
    }

    static bool separator(std::uint8_t byte) {
        return whitespace(byte) || byte == ',' || byte == ':';
    }

    void advance() {
        if (position_ >= bytes_.size())
            throw ReadFailure("json.node");
        if (position_ % 4096 == 0 && cancelled_ && cancelled_())
            throw ReadFailure("json.cancelled");
        ++position_;
    }

    void skipString() {
        advance();
        while (position_ < bytes_.size()) {
            const auto byte = bytes_[position_];
            advance();
            if (byte == '"')
                return;
            if (byte == '\\')
                advance();
        }
        throw ReadFailure("json.node");
    }

    void skipContainer() {
        std::size_t depth = 0;
        do {
            if (position_ == bytes_.size())
                throw ReadFailure("json.node");
            const auto byte = bytes_[position_];
            if (byte == '"') {
                skipString();
                continue;
            }
            if (byte == '[' || byte == '{')
                ++depth;
            else if (byte == ']' || byte == '}')
                --depth;
            advance();
        } while (depth != 0);
    }

    std::span<const std::uint8_t> bytes_;
    const std::function<bool()>& cancelled_;
    std::size_t position_ = 0;
};

} // namespace pipelang::json::detail
