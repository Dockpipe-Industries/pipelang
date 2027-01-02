// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "PixelStorage.h"
#include "Glyph.h"
#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <stb_truetype.h>

extern const unsigned char face0[], face1[], face2[];

struct Pixels::Fonts {
    stbtt_fontinfo faces[3]{};
    std::vector<const Glyph*> run;
    const std::string* input = nullptr;
    size_t offset = 0;
    int face = 0;
    int size = 0;
    std::unordered_map<std::uint64_t, Glyph> cache;

    Fonts() {
        if (!stbtt_InitFont(&faces[0], face0, 0) || !stbtt_InitFont(&faces[1], face1, 0) ||
            !stbtt_InitFont(&faces[2], face2, 0))
            throw std::runtime_error("Cannot initialize desktop fonts");
    }

    const Glyph& get(int face, int size, int code) {
        const auto key = (std::uint64_t(face) << 40) | (std::uint64_t(size) << 24) | unsigned(code);
        if (auto it = cache.find(key); it != cache.end())
            return it->second;
        auto& glyph = cache[key];
        auto& font = faces[face];
        const float scale = stbtt_ScaleForMappingEmToPixels(&font, float(size));
        int advance, bearing;
        stbtt_GetCodepointHMetrics(&font, code, &advance, &bearing);
        glyph.advance = advance * scale;
        unsigned char* mask = stbtt_GetCodepointBitmap(&font, scale, scale, code, &glyph.w, &glyph.h,
                                                        &glyph.x, &glyph.y);
        if (mask) {
            glyph.mask.assign(mask, mask + glyph.w * glyph.h);
            stbtt_FreeBitmap(mask, nullptr);
        } else {
            glyph.w = 0;
        }
        return glyph;
    }
};
