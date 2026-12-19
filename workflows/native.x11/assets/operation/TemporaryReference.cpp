// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryReference.h"

#include <cstdlib>

namespace {
int acquisitions;
int releases;
int live;

void verifyCleanup()
{
    if (acquisitions != 3 || releases != 3 || live != 0)
        std::abort();
}
}

extern "C" int AcquireReference(unsigned int key)
{
    if (key != REF_A || acquisitions >= 3)
        std::abort();
    if (acquisitions == 0 && std::atexit(verifyCleanup) != 0)
        std::abort();
    ++acquisitions;
    ++live;
    return 0;
}

extern "C" void ReleaseReference(unsigned int key)
{
    if (key != REF_A || live <= 0)
        std::abort();
    --live;
    ++releases;
}

extern "C" int ReferenceAcquisitions()
{
    return acquisitions;
}

extern "C" int ReferenceReleases()
{
    return releases;
}

extern "C" int ReferenceLive()
{
    return live;
}
