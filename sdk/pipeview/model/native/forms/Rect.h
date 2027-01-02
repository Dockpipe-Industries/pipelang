// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
struct Rect {
    int x, y, w, h;

    bool contains(int px, int py) const {
        return px >= x && py >= y && px < x + w && py < y + h;
    }

    Rect inset(int size) const {
        return {x + size, y + size, w - size * 2, h - size * 2};
    }
};
