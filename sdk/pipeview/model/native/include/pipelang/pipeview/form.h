// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PipeViewButton PipeViewButton;

/// Copy one argument including the terminator. Return one if missing or too large.
int PipeViewArgument(PipeViewButton *button, int index, char *buffer, int capacity);

/// Copy escaped button markup and its terminator. Return one if it does not fit.
int PipeViewHtml(PipeViewButton *button, char *buffer, int capacity);

/// Dispatch the exact control ID from offset through the end of the body.
/// Return zero on success, three on cancellation and one on failure.
int PipeViewSubmit(PipeViewButton *button, const char *body, int offset);

#ifdef __cplusplus
}
#endif
