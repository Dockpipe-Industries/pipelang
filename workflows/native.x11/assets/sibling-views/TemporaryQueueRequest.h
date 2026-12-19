// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Fence;
struct Semaphore;

struct QueueRequest {
    unsigned count;
    Fence* fence;
    Semaphore* const* waits;
};
