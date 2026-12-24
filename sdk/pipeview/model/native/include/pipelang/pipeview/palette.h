// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PipeViewForm PipeViewForm;

typedef struct PipeViewColor {
    double red;
    double green;
    double blue;
} PipeViewColor;

typedef struct PipeViewPalette {
    PipeViewColor background;
    PipeViewColor text;
    PipeViewColor accent;
    PipeViewColor onAccent;
    PipeViewColor control;
    PipeViewColor field;
    PipeViewColor border;
    PipeViewColor focus;
} PipeViewPalette;

/// Copy the selected form colors in Cairo's normalized RGB range.
void FormColors(PipeViewForm *form, PipeViewPalette *palette);

#ifdef __cplusplus
}
#endif
