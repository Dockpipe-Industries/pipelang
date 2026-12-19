// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryStream.h"

#include <cstdlib>
#include <cstring>

namespace {
constexpr unsigned int identifier = 0xf1234567u;
bool active = false;
int releases = 0;
}

extern "C" unsigned int StreamCreate(const StreamOptions* options, int value)
{
    if (active || value != 42 || options->capacity != 65535 || options->mode != 255)
        return 0;
    active = true;
    return identifier;
}

extern "C" void StreamRelease(unsigned int handle)
{
    if (!active || handle != identifier)
        std::abort();
    ++releases;
    active = false;
}

extern "C" int StreamWrite(unsigned int handle, const void* data, unsigned int length)
{
    if (!active || handle != identifier)
        std::abort();
    const unsigned char expected[] = {0, 0, 0x80, 0x3f, 0, 0, 0, 0x80};
    if (length != sizeof(expected) || std::memcmp(data, expected, sizeof(expected)) != 0)
        return 1;
    return 0;
}

extern "C" int StreamReleases()
{
    return releases;
}
