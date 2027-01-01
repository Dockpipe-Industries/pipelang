// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

void failProbe(unsigned line);

#ifdef USE_FRAME_POOL
void runFrameProbe(void);
void sendByte(unsigned value);
int64_t advance(int64_t state, unsigned index);
#else
static void sendByte(unsigned value);
static int64_t advance(int64_t state, unsigned index);
#endif
