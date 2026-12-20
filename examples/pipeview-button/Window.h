#pragma once

#include <X11/Xlib.h>
#include <pthread.h>

struct WindowState {
    Window window;
    KeySym key;
    unsigned width;
    unsigned height;
};

constexpr long ButtonEvents = ExposureMask | KeyPressMask | KeyReleaseMask |
    ButtonPressMask | ButtonReleaseMask | FocusChangeMask | StructureNotifyMask;

/// Map the window or read one event. Zero indicates success.
extern "C" int button_window_step(pthread_t owner,
    Display *display,
    WindowState *state,
    XEvent *event) noexcept;
