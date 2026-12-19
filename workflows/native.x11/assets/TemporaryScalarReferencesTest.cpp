// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryScalarReferences.h"
#include <cassert>
#include <pthread.h>

extern "C" int advance_scalars(pthread_t owner, int input);

int Advance(int* current, int* previous, int step)
{
    assert(current && previous && current != previous);
    *previous = *current;
    *current += step;
    return 0;
}

int main()
{
    assert(advance_scalars(pthread_self(), 39) == 42);
    assert(advance_scalars(pthread_self(), -3) == 0);
}
