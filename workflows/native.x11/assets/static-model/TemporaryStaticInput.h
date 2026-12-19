// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include <array>

struct TemporaryStaticInput {
#if defined(TEMPORARY_WRONG_STATIC_FIELD)
    float start = 0;
#else
    double start = 0;
#endif
    double increment = 0;
#if defined(TEMPORARY_LARGE_STATIC_FRAME)
    std::array<unsigned char,65536> oversized{};
#endif
};
