// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Table {
    int kind;
    int length;
    unsigned char* bytes;
};

inline constexpr int First = 17;
inline constexpr int Second = 29;
inline constexpr int LowBit = 1;
inline constexpr int HighBit = 9;
inline constexpr int LastBit = 15;

extern "C" int Submit(Table* rows, int count);
