// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pthread.h>
#include <X11/Xlib.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double x;
    double y;
} ProofMotion;

#define PROOF_OK 0
#define PROOF_GRAB_DENIED 1
#define PROOF_COOKIE_DENIED 2
#define PROOF_CANCELLED 3
#define PROOF_UNGRAB_FAILED 4
#define PROOF_MALFORMED_EVENT 5
#define PROOF_FOCUS_LOST 6
#define PROOF_ESCAPE 7
#define PROOF_WINDOW_CLOSED 8

int ProofIsCancelled(Display* display);
int x11_pointer_sample(pthread_t owner, Display* display, Window window, int xiOpcode, XEvent* event, ProofMotion* motion)
#ifdef __cplusplus
    noexcept
#endif
    ;

#ifdef __cplusplus
}
#endif
