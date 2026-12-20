#pragma once

#include <X11/Xlib.h>
#include <pthread.h>
#include <pipelang/pipeview/button.h>

#define ButtonEvents (ExposureMask | KeyPressMask | KeyReleaseMask | \
                      ButtonPressMask | ButtonReleaseMask | FocusChangeMask | StructureNotifyMask)

typedef struct InputState {
    int held[256];
} InputState;

#ifdef __cplusplus
extern "C" {
#endif

/// Entry compiled from Draw.pipe. Zero indicates a completed paint.
int paint_button(pthread_t owner,
    Display *display,
    Window window,
    PipeViewButton *button,
    int width,
    int height,
    int margin,
    int dark);

#ifdef __cplusplus
}
#endif
