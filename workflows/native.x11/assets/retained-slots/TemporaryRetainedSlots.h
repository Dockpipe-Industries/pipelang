// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "TemporarySlotAllocationInfo.h"
#include "TemporaryBudgetCell.h"

struct Device;
struct Pool;
struct Command;
struct Other;
struct Allocator;

extern "C" int ListCommands(Device* device, Pool* pool, unsigned* count, Command** output);

extern "C" int OpenDevice(int mode, Device** device);
extern "C" void CloseDevice(Device* device);
extern "C" int CreatePool(Device* device, const Allocator* allocator, Pool** pool);
extern "C" void DestroyPool(Device* device, Pool* pool, const Allocator* allocator);
extern "C" int AllocateCommands(Device* device, const AllocationInfo* info, Command** commands);
extern "C" int InspectCommand(Command* command);
extern "C" int InspectDevice(Device* device);
extern "C" int RetainedStats(int field);
