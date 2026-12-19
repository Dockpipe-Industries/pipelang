// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Device;
struct Allocation;
struct Allocator;

enum MappingStatus : unsigned long long {
    MappingOk = 0,
    MappingBusy = 7,
    MappingWideFailure = 1ULL << 32
};

extern "C" int OpenDevice(int, Device**);
extern "C" void CloseDevice(Device*);
extern "C" int Allocate(Device*, const Allocator*, Allocation**);
extern "C" void Free(Device*, Allocation*, const Allocator*);
extern "C" MappingStatus Map(Device*, Allocation*, unsigned long, unsigned long, unsigned int, void**);
extern "C" void Unmap(Device*, Allocation*);
