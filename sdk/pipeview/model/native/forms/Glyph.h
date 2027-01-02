// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include <vector>

struct Glyph {
    int x, y, w, h;
    double advance;
    std::vector<unsigned char> mask;
};
