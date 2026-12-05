// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "byte_stream.hpp"

namespace pipelang::model {

// Owns one descriptor following a successful open. The caller supplies
// an admitted path and owns the scope in which the file is used.
class RegularFileByteSource final : public ByteSource {
public:
    RegularFileByteSource() = default;
    RegularFileByteSource(const RegularFileByteSource&) = delete;
    RegularFileByteSource& operator=(const RegularFileByteSource&) = delete;
    ~RegularFileByteSource() override;

    ByteStreamStatus open(std::string_view path, const ByteStreamContext& context);
    ByteStreamIo readSome(std::span<std::uint8_t> destination,
                         const ByteStreamContext& context) override;
    ByteStreamStatus close() noexcept override;

private:
    int descriptor_ = -1;
    bool atEnd_ = false;
};

}
