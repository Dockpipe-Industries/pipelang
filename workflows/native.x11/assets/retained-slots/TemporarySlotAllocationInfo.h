// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
struct Pool;

struct AllocationInfo {
    Pool* pool;
    unsigned count;
    int mode;
};
