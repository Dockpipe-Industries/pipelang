// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
struct Pool;
struct Semaphore;
struct RelatedInfo {
    Pool* pool;
    unsigned count;
    Semaphore* const* waits;
};
