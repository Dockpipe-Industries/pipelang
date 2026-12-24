// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PipeViewButton PipeViewButton;

typedef struct PipeViewPaint {
    int width;
    int height;
    int inset;
    int thickness;
    unsigned background;
    unsigned ink;
} PipeViewPaint;

/// Copy the UTF-8 label with its terminator. Return zero on success.
int PipeViewLabel(PipeViewButton *button, char *buffer, int capacity);

/// Copy an argument by index, including the terminator. A missing or oversized argument returns one.
int PipeViewArgument(PipeViewButton *button, int index, char *buffer, int capacity);

/// Evaluate appearance for the current model and focus state.
void PipeViewProject(PipeViewButton *button, int dark, PipeViewPaint *paint);

/// Return one for a hit on an enabled button in control-local coordinates.
int PipeViewHit(PipeViewButton *button, int x, int y);

/// Return one when the focus indicator changes.
int PipeViewFocus(PipeViewButton *button, int requested);

/// Return zero for ignored input, one for success, two for cancellation or three for failure.
int PipeViewActivate(PipeViewButton *button);

#ifdef __cplusplus
}
#endif
