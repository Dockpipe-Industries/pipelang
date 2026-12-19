// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryFaultCode.h"
#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace aggregate_projection_proof {
struct AggregateError {
    FaultCode code;
    std::vector<std::exception_ptr> taskFaults;
    std::exception_ptr primary;
    std::int32_t ordinal;
    std::string detail;
    bool retryable;
    std::uint32_t sequence;
    float scale;
    std::vector<std::int32_t> positions;
};
}
