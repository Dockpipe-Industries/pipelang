#include "Canvas.h"
#include <cmath>

int KitFloorRatio(int value, int pitch) {
    return value / pitch;
}

int KitLeadingOffset(int value, int pitch) {
    return -(value % pitch);
}

void KitVisit(KitCanvas* canvas, int row, int column, int x, int y, int width, int height) {
    canvas->visit(row, column, {canvas->bounds.x + x, canvas->bounds.y + y, width, height});
}

void KitBox(KitCanvas* canvas, double x, double y, double width, double height, double radius,
            int ink, double opacity) {
    canvas->surface.fill({canvas->bounds.x + int(std::round(x)), canvas->bounds.y + int(std::round(y)),
                         int(width), int(height)}, radius, 1, canvas->colors[ink], canvas->colors[ink],
                         canvas->colors[ink], canvas->colors[ink], opacity);
}

void KitLine(KitCanvas* canvas, double x, double y, double right, double bottom, double weight, int ink) {
    const auto bounds = canvas->bounds;
    canvas->surface.line(bounds.x + x, bounds.y + y, bounds.x + right, bounds.y + bottom,
                         weight, canvas->colors[ink]);
}

void KitCaption(KitCanvas* canvas, int slot, double x, double y, double width, int size,
                int face, int ink, int center) {
    const auto bounds = canvas->bounds;
    canvas->surface.text({bounds.x + int(x), bounds.y + int(y), int(width), bounds.h},
                         canvas->captions[slot], size, face, canvas->colors[ink], center != 0);
}

void KitText(KitCanvas* canvas, int slot, double left, double right, int ink, int bold) {
    const bool row = canvas->bounds.h > 20;
    int face = row ? 0 : 2;
    if (bold)
        face = 1;
    KitCaption(canvas, slot, left, row ? 9 : 0, right - left, 13, face, ink, 0);
}

void KitGradient(KitCanvas* canvas, double x, double y, double width, double height, double radius,
                 int nw, int ne, int sw, int se, int snap) {
    auto& buffer = canvas->surface;
    buffer.fill({canvas->bounds.x + int(x), canvas->bounds.y + int(y), int(width), int(height)},
                radius, snap ? buffer.scale : 1, canvas->colors[nw], canvas->colors[ne],
                canvas->colors[sw], canvas->colors[se], 1.0);
}

void KitMark(KitCanvas* canvas, int x, int y, int mark, int hover, int selected) {
    KitCanvas glyph{canvas->surface, {canvas->bounds.x + x, canvas->bounds.y + y, 24, 24}};
    glyph.colors[2] = canvas->colors[2];
    canvas->surface.check(kit_StatusCell(canvas->surface.owner, &glyph, mark, hover, selected));
}
