// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/result.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>

namespace pipelang::native_app_v19 {

// Counts in the application ABI are 64 bits even on a 32-bit host.
inline std::size_t nativeSize(std::uint64_t count)
{
    if (count > std::numeric_limits<std::size_t>::max())
        throw model::ExecutionFailure("native count exceeds addressable storage");
    return static_cast<std::size_t>(count);
}

inline std::size_t nativeOffset(std::size_t base, std::uint64_t delta)
{
    if (delta > std::numeric_limits<std::size_t>::max() - base)
        throw model::ExecutionFailure("native offset exceeds addressable storage");
    return base + static_cast<std::size_t>(delta);
}

inline std::size_t nativeExtent(std::uint64_t count, std::uint64_t width)
{
    if (count && width > std::numeric_limits<std::size_t>::max() / count)
        throw model::ExecutionFailure("native extent exceeds addressable storage");
    return static_cast<std::size_t>(count * width);
}

}
