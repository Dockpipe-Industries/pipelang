// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryMapping.h"

#include <algorithm>
#include <array>
#include <cassert>

struct Device {
    bool active = false;
};

struct Allocation {
    bool active = false;
    bool mapped = false;
    std::array<unsigned char, 8> data{};
};

namespace {
Device device;
Allocation allocation;
int attempts = 0;
int unmapped = 0;
int freed = 0;
}

extern "C" int OpenDevice(int mode, Device** output)
{
    assert(mode == 0 && !device.active && output && !*output);
    device.active = true;
    *output = &device;
    return 0;
}

extern "C" void CloseDevice(Device* owner)
{
    assert(owner == &device && device.active && !allocation.active);
    assert(unmapped == 3 && freed == 5 && attempts == 6);
    device.active = false;
}

extern "C" int Allocate(Device* owner, const Allocator* allocator, Allocation** output)
{
    assert(owner == &device && device.active && !allocator && output && !*output);
    assert(!allocation.active && !allocation.mapped);
    allocation.data.fill(91);
    allocation.active = true;
    *output = &allocation;
    return 0;
}

extern "C" void Free(Device* owner, Allocation* child, const Allocator* allocator)
{
    assert(owner == &device && device.active && !allocator);
    assert(child == &allocation && allocation.active && !allocation.mapped);
    ++freed;
    assert(unmapped == std::min(freed, 3));
    allocation.active = false;
}

extern "C" MappingStatus Map(Device* owner, Allocation* child, unsigned long offset,
    unsigned long length, unsigned int flags, void** output)
{
    assert(owner == &device && device.active && child == &allocation && allocation.active);
    assert(!allocation.mapped && output && !*output);
    assert(offset == 1 && length == 6 && flags == 0);
    ++attempts;
    if (attempts == 5)
        return MappingWideFailure;
    *output = allocation.data.data() + offset;
    if (attempts == 6)
        return MappingWideFailure;
    if (attempts == 1)
        return MappingBusy;

    allocation.mapped = true;
    return MappingOk;
}

extern "C" void Unmap(Device* owner, Allocation* child)
{
    assert(owner == &device && device.active && child == &allocation && allocation.active);
    assert(allocation.mapped);
    std::array<unsigned char, 8> expected;
    expected.fill(91);
    if (unmapped == 0)
        expected = {91, 91, 91, 1, 2, 3, 4, 91};
    assert(allocation.data == expected);
    allocation.mapped = false;
    ++unmapped;
}
