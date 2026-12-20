#include "ModelView.hpp"
#include "CairoSurface.hpp"
#include "Window.h"

#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <cairo-xlib.h>
#include <array>
#include <iostream>
#include <memory>

namespace {
using View = button_example::SettingsViewAdapter;
constexpr int margin = 16;

struct Input {
    bool pressed = false;
    std::array<bool, 256> held{};
};

bool draw(Display *display, const WindowState &state, View &view, bool dark)
{
    std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> surface(
        cairo_xlib_surface_create(display, state.window, DefaultVisual(display, DefaultScreen(display)),
            state.width, state.height), cairo_surface_destroy);
    std::unique_ptr<cairo_t, decltype(&cairo_destroy)> context(cairo_create(surface.get()), cairo_destroy);
    CairoSurface canvas{context.get()};
    canvas.fill(0, 0, state.width, state.height, dark ? 0x162338u : 0xffffffu);
    cairo_translate(context.get(), margin, margin);
    cairo_rectangle(context.get(), 0, 0, View::width, View::height);
    cairo_clip(context.get());
    cairo_select_font_face(context.get(), "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(context.get(), 18);
    view.draw(canvas, dark);
    cairo_surface_flush(surface.get());
    return cairo_status(context.get()) == CAIRO_STATUS_SUCCESS &&
        cairo_surface_status(surface.get()) == CAIRO_STATUS_SUCCESS;
}

int run(Display *display, bool dark)
{
    Bool detectable = False;
    if (!XkbSetDetectableAutoRepeat(display, True, &detectable) || !detectable)
        return 1;

    button_example::Settings settings;
    View view(settings);
    Input input;
    WindowState state{None, NoSymbol, View::width + 2 * margin, View::height + 2 * margin};
    XEvent event{};
    const auto owner = pthread_self();
    if (button_window_step(owner, display, &state, &event) != 0)
        return 1;

    Atom close = XInternAtom(display, "WM_DELETE_WINDOW", False);
    const Atom protocols = XInternAtom(display, "WM_PROTOCOLS", False);
    XSetWMProtocols(display, state.window, &close, 1);
    bool repaint = true;
    for (;;) {
        if (repaint) {
            if (!draw(display, state, view, dark))
                return 1;
            const auto title = std::string(View::label) + " | " + std::to_string(settings.snapshot().Saves);
            XStoreName(display, state.window, title.c_str());
            XFlush(display);
            repaint = false;
        }

        if (button_window_step(owner, display, &state, &event) != 0)
            return 1;

        switch (event.type) {
        case DestroyNotify:
            return 0;
        case ClientMessage:
            if (event.xclient.message_type == protocols && event.xclient.format == 32 &&
                static_cast<Atom>(event.xclient.data.l[0]) == close)
                return 0;
            break;
        case ConfigureNotify:
            state.width = event.xconfigure.width;
            state.height = event.xconfigure.height;
            repaint = true;
            break;
        case Expose:
            repaint = event.xexpose.count == 0;
            break;
        case FocusOut:
            input = {};
            repaint = view.focus(false);
            break;
        case KeyRelease:
            if (event.xkey.keycode < input.held.size())
                input.held[event.xkey.keycode] = false;
            break;
        case KeyPress: {
            const auto code = event.xkey.keycode;
            if (code >= input.held.size() || input.held[code])
                break;

            input.held[code] = true;
            if (state.key == XK_Escape)
                return 0;
            if (state.key == XK_Tab)
                repaint = view.focus(true);
            if (state.key == XK_Return || state.key == XK_space)
                repaint = view.key(state.key == XK_Return ? "Enter" : "Space").is_success();
            break;
        }
        case ButtonPress:
        case ButtonRelease: {
            if (event.xbutton.button != Button1)
                break;

            const int x = event.xbutton.x - margin;
            const int y = event.xbutton.y - margin;
            if (event.type == ButtonPress) {
                input.pressed = view.enabled() && View::contains(x, y);
                repaint = view.focus(input.pressed);
            } else if (input.pressed) {
                input.pressed = false;
                repaint = view.click(x, y).is_success();
            }
            break;
        }
        }
    }
}
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    const std::string_view theme(argv[1]);
    if (theme != "light" && theme != "dark")
        return 2;

    // Closing the sole connection also releases its window on every exit path.
    std::unique_ptr<Display, decltype(&XCloseDisplay)> display(XOpenDisplay(nullptr), XCloseDisplay);
    if (!display) {
        std::cerr << "Cannot open X display\n";
        return 1;
    }
    return run(display.get(), theme == "dark");
}
