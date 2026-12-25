#pragma once

#ifndef PIPELANG_FORM_PORTABLE
#include <X11/Xlib.h>
#include <pthread.h>
#include <string.h>
#endif
#include <cairo/cairo.h>
#include <pipelang/pipeview/palette.h>

#define ButtonEvents (ExposureMask | KeyPressMask | KeyReleaseMask | \
                      ButtonPressMask | ButtonReleaseMask | FocusChangeMask | StructureNotifyMask)

typedef struct FormState {
    int focus;
    int pressed;
    int dark;
    int height;
    int scroll;
} FormState;

#define FormTheme 0
#define FormBlur 1
#define FormTab 2
#define FormEnter 3
#define FormSpace 4
#define FormEdit 5
#define FormDown 6
#define FormUp 7
#define FormResize 8
#define FormWheel 9

typedef struct InputState {
    int held[256];
} InputState;

#ifdef __cplusplus
extern "C" {
#endif

#ifndef PIPELANG_FORM_PORTABLE
static inline int FormSetUtf8Title(Display *display, Window window, const char *title)
{
    Atom property = XInternAtom(display, "_NET_WM_NAME", False);
    Atom encoding = XInternAtom(display, "UTF8_STRING", False);
    if (property == None || encoding == None)
        return 0;

    return XChangeProperty(display, window, property, encoding, 8, PropModeReplace,
                           (const unsigned char *)title, (int)strlen(title));
}
#endif

unsigned long FormOwner(void);
int FormPollTheme(void);
int FormWatchDisplay(PipeViewForm *form, int fd, const char *schema, const char *key);
unsigned FormPortalScheme(PipeViewForm *form);
int FormPreference(PipeViewForm *form, const char *key);
void FormSetDark(PipeViewForm *form, int dark);
int FormCount(void);
int FormLines(int width);
int FormLine(int index, int width);
int FormLeft(int index, int width);
int FormRight(int index, int width);
int FormKind(int index);
int FormTarget(int index);
// Index -1 returns the static heading or a generic window title.
int FormText(PipeViewForm *form, int index, int value, char *buffer, int capacity);
int FormChange(PipeViewForm *form, int index, unsigned long key);
#ifdef __cplusplus
int form_input(unsigned long owner, PipeViewForm *form, FormState *state,
    int action, unsigned long symbol, int shift, int x, int y, int width, int rowHeight) noexcept;
int paint_form(unsigned long owner, cairo_surface_t *surface, PipeViewForm *form,
    int width, int focus, int rowHeight, int scroll, int height) noexcept;
#endif

#ifdef __cplusplus
}
#endif
