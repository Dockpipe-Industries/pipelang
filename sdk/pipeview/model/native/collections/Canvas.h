#pragma once
#include "PixelStorage.h"
#include "KitCanvas.h"
#include <functional>

struct KitCanvas {
    Pixels& surface;
    Rect bounds;
    Ink colors[25] = {0x101622, 0xe7edf7, 0x86baff, 0x86baff, 0xa0afc4, 0x364155,
                      0x202939, 0x191f2b, 0x293344, 0x1f2b3d, 0xabd4ff,
                      0x192b42, 0x10141f, 0x1c1a31, 0x050815, 0x000000, 0x384255,
                      0x242d3e, 0x191e2a, 0x111621, 0x171e29, 0x1a2230, 0x293243,
                      0xe3ebff, 0x48556c};
    std::string captions[2];
    std::function<void(int, int, Rect)> visit;
    std::function<int(int, int)> metric;
    std::function<void(int, int)> emitLine;
};
