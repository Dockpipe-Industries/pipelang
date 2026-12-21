#pragma once

#include <X11/Xlib.h>
#include <pthread.h>
#include <pipelang/pipeview/palette.h>

#define ButtonEvents (ExposureMask | KeyPressMask | KeyReleaseMask | \
                      ButtonPressMask | ButtonReleaseMask | FocusChangeMask | StructureNotifyMask)

typedef struct InputState {
    int held[256];
} InputState;

#ifdef __cplusplus
extern "C" {
#endif

int FormWatchDisplay(PipeViewForm *form, int fd, const char *schema, const char *key);
unsigned FormPortalScheme(PipeViewForm *form);
int FormPreference(PipeViewForm *form, const char *key);
void FormSetDark(PipeViewForm *form, int dark);
int FormCount(void);
int FormKind(int index);
int FormTarget(int index);
// Index -1 returns the static heading or a generic window title.
int FormText(PipeViewForm *form, int index, int value, char *buffer, int capacity);
int FormChange(PipeViewForm *form, int index, unsigned long key);
#ifdef __cplusplus
int paint_form(pthread_t owner, Display *display, Window window, PipeViewForm *form,
    int width, int height, int focus, int rowHeight) noexcept;
#endif

#ifdef __cplusplus
}
#endif
