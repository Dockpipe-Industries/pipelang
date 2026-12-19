// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <string_view>

struct ArithmeticCase {
    std::int64_t operation;
    std::int64_t left;
    std::int64_t right;
    std::int64_t expected;
    std::string_view error;
};
