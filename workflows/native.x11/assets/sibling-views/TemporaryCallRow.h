// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Semaphore;

struct CallRow {
    unsigned stage;
    Semaphore* module;
    const char* label;
};
