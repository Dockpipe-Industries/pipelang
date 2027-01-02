// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "PixelStorage.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#define STB_TRUETYPE_IMPLEMENTATION
#include "PixelFonts.h"

namespace {
int codepoint(const std::string& text, size_t& offset) {
    unsigned char first = text[offset++];
    if (first < 128)
        return first;
    int count = 1;
    if (first >= 240)
        count = 3;
    else if (first >= 224)
        count = 2;
    int value = first & (63 >> count);
    while (count-- > 0 && offset < text.size())
        value = value * 64 + (text[offset++] & 63);
    return value;
}
}

Pixels::Pixels() : fonts(std::make_unique<Fonts>()) {}
Pixels::~Pixels() = default;

void Pixels::check(int status) {
    if (status && !error)
        error = status;
}

void Pixels::begin(unsigned long thread, int w, int h, int density) {
    owner = thread;
    error = 0;
    scale = std::clamp(density, 1, 2);
    width = w * scale;
    height = h * scale;
    clip = {0, 0, w, h};
    pixels.resize(size_t(width) * height);
    if (fonts->cache.size() > 4096)
        fonts->cache.clear();
}

void Pixels::fill(Rect bounds, double radius, int snap, Ink nw, Ink ne, Ink sw, Ink se, double opacity) {
    check(pv_Fill(owner, this, bounds.x * scale, bounds.y * scale, bounds.w * scale, bounds.h * scale,
                  radius * scale, snap, nw, ne, sw, se, opacity, clip.x * scale, clip.y * scale,
                  (clip.x + clip.w) * scale, (clip.y + clip.h) * scale));
}

void Pixels::line(double x, double y, double right, double bottom, double weight, Ink ink) {
    check(pv_Stroke(owner, this, x, y, right, bottom, weight, ink, scale));
}

void Pixels::text(Rect bounds, const std::string& value, int size, int face, Ink ink, bool center) {
    fonts->run.clear();
    fonts->input = &value;
    fonts->offset = 0;
    fonts->size = size * scale;
    fonts->face = face;
    check(pv_Text(owner, this, bounds.x * scale, bounds.y * scale, bounds.w * scale, size * scale, ink, center));
    fonts->input = nullptr;
}

int PVQuotient(int value, int divisor) {
    return value / divisor;
}

double PVByte(int value, int shift) {
    return (unsigned(value) >> shift) & 255;
}

int PVTruncate(double value) {
    return int(value);
}

int PVCeil(double value) {
    return int(std::ceil(value));
}

int PVRound(double value) {
    return int(std::round(value));
}

double PVRoot(double value) {
    return std::sqrt(value);
}

double PVHypot(double x, double y) {
    return std::hypot(x, y);
}

double PVRatio(double value, double divisor) {
    return value / divisor;
}

int PVRead(Pixels* buffer, int x, int y) {
    if (unsigned(x) >= unsigned(buffer->width) || unsigned(y) >= unsigned(buffer->height))
        return 0;
    return buffer->pixels[size_t(y) * buffer->width + x] & 0xffffff;
}

void PVWrite(Pixels* buffer, int x, int y, int color) {
    if (unsigned(x) < unsigned(buffer->width) && unsigned(y) < unsigned(buffer->height))
        buffer->pixels[size_t(y) * buffer->width + x] = 0xff000000 | unsigned(color);
}

int PVMix(Pixels* buffer, int a, int b, int alpha) {
    return pv_Blend(buffer->owner, a, b, alpha);
}

int PVSpan(Pixels* buffer, int x, int y, int width, double edge, int first, int end,
           int a, int b, double opacity) {
    return pv_Span(buffer->owner, buffer, x, y, width, edge, first, end, a, b, opacity);
}

int PVLine(Pixels* buffer, double x, double y, double right, double bottom, double weight,
           int ink, double scale, int row, int start, int end) {
    return pv_Line(buffer->owner, buffer, x, y, right, bottom, weight, ink, scale, row, start, end);
}

void PVComposite(Pixels* buffer, int x, int y, int ink, double alpha) {
    const auto bounds = buffer->clip;
    int scale = buffer->scale;
    buffer->check(pv_Composite(buffer->owner, buffer, x, y, ink, alpha, bounds.x * scale, bounds.y * scale,
                               (bounds.x + bounds.w) * scale, (bounds.y + bounds.h) * scale));
}

static const Glyph& glyphAt(Pixels* buffer, int index) {
    auto& fonts = *buffer->fonts;
    if (index < 0)
        return fonts.get(fonts.face, fonts.size, 0x2026);
    return *fonts.run.at(size_t(index));
}

double PVAdvance(Pixels* buffer, int index) {
    auto& fonts = *buffer->fonts;
    if (index == int(fonts.run.size())) {
        if (fonts.offset >= fonts.input->size())
            return -1;
        int code = codepoint(*fonts.input, fonts.offset);
        fonts.run.push_back(&fonts.get(fonts.face, fonts.size, std::max(32, code)));
    }
    return glyphAt(buffer, index).advance;
}

int PVMetric(Pixels* buffer, int index, int metric) {
    const auto& glyph = glyphAt(buffer, index);
    const int values[] = {glyph.w, glyph.h, glyph.x, glyph.y};
    return values[metric];
}

double PVCoverage(Pixels* buffer, int index, int x, int y) {
    const auto& glyph = glyphAt(buffer, index);
    return glyph.mask.at(size_t(y) * glyph.w + x) / 255.0;
}

int PVGlyph(Pixels* buffer, int index, int pen, int baseline, int ink) {
    return pv_Glyph(buffer->owner, buffer, index, pen, baseline, ink);
}

void PVStore(Pixels* buffer, int x, int y, int count, int color) {
    if (unsigned(y) >= unsigned(buffer->height) || count < 1)
        return;
    const int first = std::max(0, x);
    const auto end = std::min<std::int64_t>(buffer->width, std::int64_t{x} + count);
    if (first >= end)
        return;
    auto* destination = buffer->pixels.data() + size_t(y) * buffer->width + first;
    std::fill_n(destination, end - first, 0xff000000 | unsigned(color));
}

int PVBand(Pixels* buffer, int x, int y, int width, int height, double radius, int snap,
           int nw, int ne, int sw, int se, double opacity, int left, int top, int right, int bottom) {
    return pv_Band(buffer->owner, buffer, x, y, width, height, radius, snap, nw, ne, sw, se,
                   opacity, left, top, right, bottom);
}
