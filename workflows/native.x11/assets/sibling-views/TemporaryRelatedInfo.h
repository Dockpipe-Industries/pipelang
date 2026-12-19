// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "TemporaryCallRow.h"
struct Pool;
struct Semaphore;
struct RelatedInfo {
    Pool* pool;
    unsigned count;
    Semaphore* const* waits;
    unsigned import;
    const CallRow* rows;
};
