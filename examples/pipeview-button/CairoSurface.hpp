#pragma once

#include <cairo.h>
#include <string_view>

// A borrowed drawing context shared by the image and window consumers.
struct CairoSurface {
    cairo_t *context;

    /// Set an opaque RGB source for the next primitive.
    void color(unsigned rgb) const
    {
        cairo_set_source_rgb(context, (rgb >> 16) / 255.0, ((rgb >> 8) & 255) / 255.0, (rgb & 255) / 255.0);
    }

    /// Fill the rectangle in control-local coordinates.
    void fill(int x, int y, int width, int height, unsigned rgb) const
    {
        color(rgb);
        cairo_rectangle(context, x, y, width, height);
        cairo_fill(context);
    }

    /// Stroke a focus outline centered on the rectangle.
    void stroke(int x, int y, int width, int height, int thickness, unsigned rgb) const
    {
        color(rgb);
        cairo_set_line_width(context, thickness);
        cairo_rectangle(context, x, y, width, height);
        cairo_stroke(context);
    }

    /// Center a compiler-owned, NUL-terminated UTF-8 label.
    void centerText(int width, int height, std::string_view label, unsigned rgb) const
    {
        color(rgb);
        cairo_text_extents_t bounds;
        // The compiler supplies a NUL-terminated literal.
        cairo_text_extents(context, label.data(), &bounds);
        cairo_move_to(context, (width - bounds.width) / 2 - bounds.x_bearing,
            (height - bounds.height) / 2 - bounds.y_bearing);
        cairo_show_text(context, label.data());
    }
};
