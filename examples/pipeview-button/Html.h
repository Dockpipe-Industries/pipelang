#pragma once
#include <pipelang/pipeview/form.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Copy the current Settings.Saves integer as decimal text, including its terminator.
int PipeViewInteger_Saves(PipeViewButton *button, char *buffer, int capacity);

#ifdef __cplusplus
}
#endif
