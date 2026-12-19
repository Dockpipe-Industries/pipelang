#include "ModelView.hpp"

#include <cairo.h>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace {
using View = button_example::SettingsViewAdapter;

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

// An offscreen test sink. Geometry, color selection and input belong to the adapter.
struct Image {
    cairo_t *context;

    void color(unsigned rgb) const
    {
        cairo_set_source_rgb(context, (rgb >> 16) / 255.0, ((rgb >> 8) & 255) / 255.0, (rgb & 255) / 255.0);
    }

    void fill(int x, int y, int width, int height, unsigned rgb) const
    {
        color(rgb);
        cairo_rectangle(context, x, y, width, height);
        cairo_fill(context);
    }

    void stroke(int x, int y, int width, int height, int thickness, unsigned rgb) const
    {
        color(rgb);
        cairo_set_line_width(context, thickness);
        cairo_rectangle(context, x, y, width, height);
        cairo_stroke(context);
    }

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

    unsigned pixel(int x, int y) const
    {
        auto *surface = cairo_get_target(context);
        cairo_surface_flush(surface);
        const auto *row = cairo_image_surface_get_data(surface) + y * cairo_image_surface_get_stride(surface);
        return reinterpret_cast<const std::uint32_t *>(row)[x] & 0xffffffu;
    }
};

void checkRendering(View &view, Image &image, bool dark)
{
    const auto ink = dark ? 0x162338u : 0xffffffu;
    const auto background = dark ? 0xa8ceffu : 0x174ea6u;
    view.focus(false);
    view.draw(image, dark);
    require(image.pixel(4, 4) == background, "unexpected focus ring");
    require(view.focus(true) && !view.focus(true), "focus invalidation");
    view.draw(image, dark);
    require(image.pixel(4, 4) == ink && image.pixel(9, 9) == background, "focus or background");

    bool visibleText = false;
    for (int y = 12; y < View::height - 12; ++y)
        for (int x = 12; x < View::width - 12; ++x)
            visibleText |= image.pixel(x, y) != background;
    require(visibleText, "missing label pixels");
    const auto path = dark ? "dark.png" : "light.png";
    require(cairo_surface_write_to_png(cairo_get_target(image.context), path) == CAIRO_STATUS_SUCCESS,
        "failed to save rendered output");
}
}

int main()
{
    static_assert(View::id == "save" && View::label == "Save");
    static_assert(View::width == 160 && View::height == 56);
    static_assert(View::contains(0, 0) && View::contains(159, 55));
    static_assert(!View::contains(-1, 0) && !View::contains(0, 56));

    button_example::Settings settings;
    View view(settings);
    require(!view.key("Enter").is_success(), "unfocused key accepted");
    require(!view.click(160, 0).is_success(), "outside click accepted");
    require(view.click(80, 28).is_success(), "click rejected");
    require(view.key("Enter").is_success() && view.key("Space").is_success(), "focused key rejected");
    require(!view.key("Escape").is_success() && settings.snapshot().Saves == 3, "dispatch count");

    std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> surface(
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, View::width, View::height), cairo_surface_destroy);
    std::unique_ptr<cairo_t, decltype(&cairo_destroy)> context(cairo_create(surface.get()), cairo_destroy);
    cairo_select_font_face(context.get(), "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(context.get(), 18);
    Image image{context.get()};
    checkRendering(view, image, false);
    checkRendering(view, image, true);

    constexpr int draws = 10000;
    const auto start = std::chrono::steady_clock::now();
    for (int index = 0; index < draws; ++index)
        view.draw(image, index % 2 == 0);
    cairo_surface_flush(surface.get());
    const auto elapsed = std::chrono::steady_clock::now() - start;
    require(cairo_status(context.get()) == CAIRO_STATUS_SUCCESS, "drawing failed");
    std::cout << draws << " warm draws, "
              << std::chrono::duration<double, std::micro>(elapsed).count() / draws << " us/draw\n";

    require(settings.Lock().is_success() && !view.enabled(), "enabled binding");
    require(!view.click(10, 10).is_success() && !view.key("Space").is_success(), "disabled activation");
    require(settings.snapshot().Saves == 3, "disabled click changed model");
}
