// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "Pixels.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct Rect {
    int x, y, w, h;

    bool contains(int px, int py) const {
        return px >= x && py >= y && px < x + w && py < y + h;
    }

    Rect inset(int size) const {
        return {x + size, y + size, w - size * 2, h - size * 2};
    }
};

using Ink = std::uint32_t;

struct Pixels {
    Pixels();
    ~Pixels();
    struct Fonts;
    std::unique_ptr<Fonts> fonts;
    unsigned long owner = 0;
    int width = 0;
    int height = 0;
    int scale = 1;
    Rect clip{};
    std::vector<Ink> pixels;
    void begin(unsigned long thread, int w, int h, int density);
    void fill(Rect bounds, double radius, int snap, Ink nw, Ink ne, Ink sw, Ink se, double opacity);
    void line(double x, double y, double right, double bottom, double weight, Ink ink);
    void text(Rect bounds, const std::string& value, int size, int face, Ink ink, bool center);
    void check(int status);
    int error = 0;
};
