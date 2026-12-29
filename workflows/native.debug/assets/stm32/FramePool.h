// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>
#include "stm32f4xx.h"

// Single foreground owner, fixed-size LIFO storage. Interrupts may never
// borrow or release a frame, even when capacity remains.
typedef struct {
    int64_t state;
    unsigned index;
} AlarmFrame;

enum { frameCapacity = 4 };
typedef struct {
    AlarmFrame frames[frameCapacity];
    unsigned used;
    unsigned peak;
} FramePool;

static inline AlarmFrame *borrowFrame(FramePool *pool)
{
    if (__get_IPSR() != 0 || pool->used >= frameCapacity)
        return 0;

    AlarmFrame *frame = &pool->frames[pool->used++];
    if (pool->used > pool->peak)
        pool->peak = pool->used;
    return frame;
}

static inline int releaseFrame(FramePool *pool, AlarmFrame *frame)
{
    if (__get_IPSR() != 0 || !pool->used || frame != &pool->frames[pool->used - 1])
        return 0;

    frame->state = 0;
    frame->index = 0;
    --pool->used;
    return 1;
}
