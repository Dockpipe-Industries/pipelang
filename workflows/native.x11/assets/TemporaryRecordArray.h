// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Base {
    int tag;
};

struct Derived {
    int tag;
    int key;
    int x;
    int y;
};

struct Parent {
    int count;
    Base** items;
};

inline constexpr int Kind = 7;

extern "C" Parent* Get(int* count);
extern "C" void Release(Parent* records);
