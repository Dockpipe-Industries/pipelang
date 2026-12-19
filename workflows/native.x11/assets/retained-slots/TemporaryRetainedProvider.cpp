// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryRetainedSlots.h"
#include "TemporaryDevice.h"
#include "TemporaryPool.h"
#include "TemporaryCommand.h"
#include <array>
#include <cassert>
#include <cstdlib>

namespace {
Device device;
Pool pool;
std::array<Command, 64> commands;
int poolCloses = 0;
int allocations = 0;
int activeCommands = 0;
int implicitReleases = 0;
int deviceCloses = 0;
int inspections = 0;
int trace = 0;
bool registered = false;
bool expectExitTrace = false;

void verifyExit()
{
    assert(!device.open && !pool.open && activeCommands == 0);
    if (expectExitTrace)
        assert(trace == 79);
}
}

extern "C" int OpenDevice(int mode, Device** output)
{
    assert(!device.open && !pool.open && output && !*output && mode == 0);
    if (!registered) {
        assert(std::atexit(verifyExit) == 0);
        registered = true;
    }
    device.open = true;
    *output = &device;
    return 0;
}
extern "C" void CloseDevice(Device* value)
{
    assert(value == &device && device.open && !pool.open && activeCommands == 0);
    device.open = false;
    ++deviceCloses;
    if (expectExitTrace)
        trace = trace * 10 + 9;
}
extern "C" int CreatePool(Device* value, const Allocator* allocator, Pool** output)
{
    assert(value == &device && device.open && !pool.open && !allocator && output && !*output);
    pool.open = true;
    *output = &pool;
    return 0;
}
extern "C" void DestroyPool(Device* value, Pool* selected, const Allocator* allocator)
{
    assert(value == &device && device.open && selected == &pool && pool.open && !allocator);
    for (auto& command : commands) {
        if (command.active) {
            command.active = false;
            --activeCommands;
            ++implicitReleases;
        }
    }
    pool.open = false;
    ++poolCloses;
    if (expectExitTrace)
        trace = trace * 10 + 7;
}
extern "C" int AllocateCommands(Device* value, const AllocationInfo* info, Command** output)
{
    assert(value == &device && device.open && pool.open && info && info->pool == &pool);
    assert(info->count >= 1 && info->count <= commands.size() && output && activeCommands == 0);
    for (unsigned index = 0; index < info->count; ++index)
        assert(!output[index]);
    ++allocations;
    if (info->mode == 1) {
        // A failed provider may overwrite outputs, but promises no resources escaped.
        output[0] = &commands[0];
        return -7;
    }
    if (info->mode == 4)
        return 0;
    for (unsigned index = 0; index < info->count; ++index) {
        if (info->mode == 2 && index != 0)
            break;
        if (info->mode == 3 && index != 0) {
            output[index] = &commands[0];
            continue;
        }
        auto& command = commands[index];
        command.active = true;
        command.value = 30 + static_cast<int>(index);
        ++activeCommands;
        output[index] = &command;
    }
    return 0;
}
extern "C" int ListCommands(Device* value, Pool* selected, unsigned* count, Command** output)
{
    assert(value == &device && device.open && selected == &pool && pool.open);
    assert(count && *count == 3 && output && !output[0] && !output[1] && !output[2]);
    static int attempt = 0;
    ++attempt;
    if (attempt == 1) {
        output[0] = &commands[0];
        *count = 1;
        return -7;
    }
    if (attempt == 3) {
        *count = 4;
        return 0;
    }
    if (attempt == 4) {
        *count = 0;
        return 0;
    }
    *count = 2;
    const AllocationInfo request{selected, *count, 0};
    return AllocateCommands(value, &request, output);
}

extern "C" int InspectCommand(Command* command)
{
    assert(device.open && pool.open && command && command->active);
    ++inspections;
    return command->value;
}
extern "C" int InspectDevice(Device* value)
{
    assert(value == &device && device.open && !pool.open);
    return 42;
}
extern "C" int RetainedStats(int field)
{
    switch (field) {
    case 0:
        return poolCloses;
    case 1:
        return allocations;
    case 2:
        return activeCommands;
    case 3:
        return implicitReleases;
    case 4:
        return deviceCloses;
    case 5:
        return inspections;
    case 6:
        return pool.open ? 1 : 0;
    case 7:
        return device.open ? 1 : 0;
    case 8:
        trace = 0;
        return 0;
    case 9:
        expectExitTrace = true;
        return 0;
    default:
        std::abort();
    }
}
