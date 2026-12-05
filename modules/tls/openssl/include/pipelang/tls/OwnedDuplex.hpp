// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Operation.hpp"

#include <cstddef>
#include <span>

namespace pipelang::tls {

struct IoResult {
    Status status;
    std::size_t bytes = 0;
};

// Takes exclusive ownership of a single connected transport. Implementations
// must bound I/O by Operation, and release the transport on destruction.
class OwnedDuplex {
public:
    virtual ~OwnedDuplex() = default;

    // Success advances by 1..buffer.size(). Other outcomes transfer zero bytes.
    // EndOfStream is only valid on read.
    virtual IoResult read(std::span<std::byte> buffer, const Operation& operation) noexcept = 0;
    virtual IoResult write(std::span<const std::byte> buffer, const Operation& operation) noexcept = 0;
};

}
