#pragma once

#if __has_include(<SDL.h>)
#include <SDL.h>
#else
#include <SDL2/SDL.h>
#endif
#include "Window.h"

// The SDL surface is borrowed until the next window resize or destruction.
// Wrap its storage only for the duration of one synchronous Cairo paint.
#ifdef __cplusplus
extern "C" {
#endif
static inline cairo_surface_t *FormWindowSurface(SDL_Window *window)
{
    SDL_Surface *frame = SDL_GetWindowSurface(window);
    if (!frame || SDL_MUSTLOCK(frame) || frame->format->BytesPerPixel != 4 ||
        frame->format->Rmask != 0xff0000 || frame->format->Gmask != 0xff00 ||
        frame->format->Bmask != 0xff)
        return NULL;
    return cairo_image_surface_create_for_data((unsigned char *)frame->pixels,
        CAIRO_FORMAT_RGB24, frame->w, frame->h, frame->pitch);
}
#ifdef __cplusplus
}
#endif
