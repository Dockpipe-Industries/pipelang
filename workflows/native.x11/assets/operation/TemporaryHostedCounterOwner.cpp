// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Test-only provider instrumentation: cleanup must return to its native owner.
#include "TemporaryCounter.h"

#include <cstdlib>
#include <pthread.h>

extern "C" ProofCounter* HostedCounterOpen(int initial);
extern "C" void HostedCounterClose(ProofCounter *counter);

namespace {
pthread_t owner{};
}

extern "C" ProofCounter* CounterOpen(int initial)
{
    auto* counter = HostedCounterOpen(initial);
    if (counter)
        owner = pthread_self();
    return counter;
}

extern "C" void CounterClose(ProofCounter *counter)
{
    if (!pthread_equal(pthread_self(), owner))
        std::abort();
    HostedCounterClose(counter);
}
