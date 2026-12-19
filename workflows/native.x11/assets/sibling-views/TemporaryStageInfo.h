// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Pool;
struct Fence;
struct StageInfo {
    Pool* pool;
    Fence* fence;
    unsigned count;
    int mode;
};
