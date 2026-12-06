// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <chrono>
#include <cstdint>

namespace pipelang::model::detail {

inline constexpr auto maximumProcessTimeout = std::chrono::hours(24);
inline constexpr auto maximumProcessTimeoutMilliseconds =
    std::chrono::duration_cast<std::chrono::milliseconds>(maximumProcessTimeout).count();
inline constexpr std::int64_t minimumStopGraceMilliseconds = 0;
inline constexpr std::int64_t minimumStopReapMilliseconds = 1;

constexpr bool validStopTimeouts(std::int64_t grace, std::int64_t reap)
{
    return grace >= minimumStopGraceMilliseconds && grace <= maximumProcessTimeoutMilliseconds &&
        reap >= minimumStopReapMilliseconds && reap <= maximumProcessTimeoutMilliseconds;
}

}
