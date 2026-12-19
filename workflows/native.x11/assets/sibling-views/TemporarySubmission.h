// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
struct Command;
struct Semaphore;
struct Submission {
    unsigned waitCount;
    Semaphore* const* waits;
    const unsigned* stages;
    unsigned commandCount;
    Command* const* commands;
    unsigned signalCount;
    Semaphore* const* signals;
};
