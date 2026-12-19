// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporarySiblingViews.h"
#include "TemporaryDeviceState.h"
#include "TemporaryPoolState.h"
#include "TemporarySemaphoreState.h"
#include "TemporaryFenceState.h"
#include "TemporaryQueueState.h"
#include <array>
#include <cassert>

extern "C" void SiblingReentryProbe() noexcept;
extern "C" int SiblingReentryRefusals() noexcept;
namespace {
std::array<Device,2> devices;
std::array<Pool,2> pools;
std::array<Semaphore,4> semaphores;
std::array<Fence,2> fences;
std::array<Queue,2> queues;
int submissions = 0;
int waits = 0;
int resets = 0;
int queries = 0;
int closes = 0;
int lastCommand = -1;
Pool* linkedPool = nullptr;
int linkedStarts = 0;
int linkedStops = 0;
}
extern "C" int OpenDevice(int index, Device** output)
{
    assert(index >= 0 && index < 2 && output && !*output);
    auto& device = devices[static_cast<unsigned>(index)];
    assert(!device.open);
    device.open = true;
    *output = &device;
    return 0;
}
extern "C" void CloseDevice(Device* device)
{
    assert(device && device->open);
    for (const auto& pool : pools)
        assert(!pool.open || pool.device != device);
    for (const auto& semaphore : semaphores)
        assert(!semaphore.open || semaphore.device != device);
    for (const auto& fence : fences)
        assert(!fence.open || fence.device != device);
    device->open = false;
    ++closes;
}
extern "C" int CreatePool(Device* device, const Allocator* allocator, Pool** output)
{
    assert(device && device->open && !allocator && output && !*output);
    for (auto& pool : pools) {
        if (!pool.open) {
            pool.device = device;
            pool.open = true;
            *output = &pool;
            return 0;
        }
    }
    return 1;
}
extern "C" void DestroyPool(Device* device, Pool* pool, const Allocator* allocator)
{
    assert(device && device->open && pool && pool->open && pool->device == device && !allocator);
    assert(pool != linkedPool);
    for (auto& command : pool->commands)
        command.active = false;
    SiblingReentryProbe();
    pool->open = false;
}
extern "C" int AllocateCommands(Device* device, const AllocationInfo* info, Command** output)
{
    assert(info && info->pool && info->pool->open && info->pool->device == device && info->count == 2);
    for (unsigned index = 0; index < info->count; ++index) {
        auto& command = info->pool->commands[index];
        assert(!command.active && !output[index]);
        command = {device, info->pool, true};
        output[index] = &command;
    }
    return 0;
}
extern "C" int AllocateCommand(Device* device, const StageInfo* info, Command** output)
{
    assert(info && info->pool && info->pool->open && info->pool->device == device);
    assert(info->fence && info->fence->open && info->fence->device == device);
    assert(info->count == 1 && output && !*output);
    if (info->mode == 2) {
        *output = &info->pool->commands[0];
        return 9;
    }
    if (info->mode == 5)
        return 0;
    const unsigned index = info->mode == 1 ? 1 : 0;
    auto& command = info->pool->commands[index];
    assert(!command.active);
    if (index == 1)
        assert(info->pool->commands[0].active);
    command = {device, info->pool, false};
    *output = &command;
    return 0;
}

extern "C" void UpdateCommand(Device* device, const CommandUpdate* update)
{
    assert(update && update->command && update->command->device == device);
    assert(!update->command->active);
    update->command->active = true;
}

extern "C" int ReadCommandIndex(Device* device, unsigned count, Command* const* commands)
{
    assert(count == 1 && commands && *commands);
    const auto* command = *commands;
    assert(command->active && command->device == device && command->pool->open);
    return static_cast<int>(command - command->pool->commands.data());
}

extern "C" int CreateSemaphore(Device* device, const Allocator* allocator, Semaphore** output)
{
    assert(device && device->open && !allocator && output && !*output);
    for (auto& value : semaphores) {
        if (!value.open) {
            value = {device, true};
            *output = &value;
            return 0;
        }
    }
    return 1;
}
extern "C" void DestroySemaphore(Device* device, Semaphore* value, const Allocator* allocator)
{
    assert(device && device->open && value && value->open && value->device == device && !allocator);
    value->open = false;
}
extern "C" int CreateFence(Device* device, const Allocator* allocator, Fence** output)
{
    assert(device && device->open && !allocator && output && !*output);
    for (auto& value : fences) {
        if (!value.open) {
            value = {device, true};
            *output = &value;
            return 0;
        }
    }
    return 1;
}
extern "C" int CreateWordFence(Device* device, const WordInput* input,
    const Allocator* allocator, Fence** output)
{
    assert(input && input->bytes == 8 && input->words);
    assert(input->words[0] == 17 && input->words[1] == 0x80000000u);
    return CreateFence(device, allocator, output);
}

extern "C" void DestroyFence(Device* device, Fence* value, const Allocator* allocator)
{
    assert(device && device->open && value && value->open && value->device == device && !allocator);
    value->open = false;
}
extern "C" void GetQueue(Device* device, unsigned family, unsigned index, Queue** output)
{
    assert(device && device->open && family == 0 && index == 0 && output && !*output);
    ++queries;
    const auto selected = static_cast<std::size_t>(device - devices.data());
    queues[selected] = {device, true};
    *output = &queues[selected];
}
extern "C" QueueStatus SelectQueue(Device* device, const QueueRequest* request, Queue** output)
{
    assert(request && request->count == 1 && request->fence && request->waits);
    assert(request->fence->open && request->fence->device == device);
    assert(request->waits[0]->open && request->waits[0]->device == device);
    GetQueue(device, 0, 0, output);
    return QueueReady;
}

extern "C" int Submit(Queue* queue, unsigned count, const Submission* info, Fence* fence)
{
    assert(queue && queue->open && queue->device->open && count == 1 && info && fence && fence->open);
    assert(info->waitCount == 1 && info->commandCount == 1 && info->signalCount == 1);
    assert(info->waits && info->signals && info->commands && info->stages && *info->stages == 16);
    // Entry creates the wait semaphore first and the signal semaphore second.
    assert(info->waits[0] == &semaphores[0]);
    assert(info->signals[0] == &semaphores[1]);
    assert(info->waits[0]->open && info->waits[0]->device == queue->device);
    assert(info->signals[0]->open && info->signals[0]->device == queue->device);
    assert(info->commands[0]->active && info->commands[0]->device == queue->device);
    assert(fence->device == queue->device);
    lastCommand = static_cast<int>(info->commands[0] - info->commands[0]->pool->commands.data());
    ++submissions;
    SiblingReentryProbe();
    return 0;
}
extern "C" int CheckOriginal(const Submission* info)
{
    assert(info && !info->waits && !info->signals && !info->commands && !info->stages);
    return 0;
}
extern "C" int WaitFences(Device* device, unsigned count, Fence* const* values, unsigned all, unsigned long timeout)
{
    assert(device && device->open && count == 1 && values && values[0]->open);
    assert(values[0]->device == device && all == 1 && timeout == 0);
    ++waits;
    return 0;
}
extern "C" int ResetFences(Device* device, unsigned count, Fence* const* values)
{
    assert(device && device->open && count == 1 && values && values[0]->open && values[0]->device == device);
    ++resets;
    return 0;
}
extern "C" void CheckOffsets(Device* device, unsigned count, const unsigned* offsets)
{
    assert(device && device->open && count == 0 && !offsets);
}

extern "C" void CheckInputs(Device* device, int readings, const FenceReading* samples,
    unsigned offsets, const unsigned* positions, const FenceReading* result)
{
    assert(device && device->open);
    assert(readings == 0 && !samples && offsets == 0 && !positions);
    assert(result && result->status == 37);
}

extern "C" int SiblingStats(int field)
{
    switch (field) {
    case 0: return submissions;
    case 1: return waits;
    case 2: return resets;
    case 3: return queries;
    case 4: return SiblingReentryRefusals();
    case 5: return closes;
    case 6: return lastCommand;
    case 7: return linkedStarts;
    case 8: return linkedStops;
    default: return -1;
    }
}

extern "C" int CreateLinkedFence(Device* device, const AllocationInfo* info,
    const Allocator* allocator, Fence** output)
{
    assert(info && info->pool && info->pool->open && !linkedPool);
    ++linkedStarts;
    if (info->count != 4)
        return -7;

    const int status = CreateFence(device, allocator, output);
    if (status == 0)
        linkedPool = info->pool;
    return status;
}

extern "C" void DestroyLinkedFence(Device* device, Fence* value, const Allocator* allocator)
{
    assert(linkedPool && linkedPool->open);
    DestroyFence(device, value, allocator);
    linkedPool = nullptr;
    ++linkedStops;
}

extern "C" int CreateCommandFence(Device* device, const CommandInfo* info,
    const Allocator* allocator, Fence** output)
{
    assert(info && info->command && info->command->active);
    Pool* pool = info->command->pool;
    assert(pool && pool->open && !linkedPool && info->command == &pool->commands[1]);
    const int status = CreateFence(device, allocator, output);
    if (status == 0)
        linkedPool = pool;
    return status;
}

extern "C" int CreateRelatedFence(Device* device, const RelatedInfo* info,
    const Allocator* allocator, Fence** output)
{
    assert(info && info->pool && info->pool->device == device && info->pool->open);
    assert(info->count == 1 && info->waits && *info->waits);
    assert((*info->waits)->device == device && (*info->waits)->open && !linkedPool);
    const int status = CreateFence(device, allocator, output);
    if (status == 0)
        linkedPool = info->pool;
    return status;
}

extern "C" int ObservePool(Device* device, Pool* pool, Semaphore* signal)
{
    assert(device && device->open && pool && pool->open && pool == linkedPool);
    assert(signal && signal->open && signal->device == device && pool->device == device);
    return 37;
}

extern "C" int ObserveRelated(Device* device, const RelatedInfo* info)
{
    assert(info && info->count == 1 && info->waits);
    return ObservePool(device, info->pool, info->waits[0]);
}

extern "C" int ReadWords(Device* device, unsigned long bytes, void* destination)
{
    if (!device || bytes != 2 * sizeof(unsigned long) || !destination)
        return 1;

    auto* words = static_cast<unsigned long*>(destination);
    if (words[0] || words[1])
        return 2;

    words[0] = 17;
    words[1] = 31;
    return 0;
}

extern "C" int ObserveTable(Device* device, const MeasuredTable* table)
{
    assert(device && table && table->count == 2 && table->rows);
    assert(table->rows[0].index == 7 && table->rows[0].length == 11);
    assert(table->rows[1].index == 8 && table->rows[1].length == 13);
    return 0;
}
