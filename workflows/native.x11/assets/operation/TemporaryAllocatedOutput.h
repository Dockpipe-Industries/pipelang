// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct AllocationRecord {
    int value;
};

inline constexpr unsigned long AllocationZero = 0;

extern "C" int AllocateWords(int mode, unsigned long* count, unsigned char** data);
extern "C" void ReleaseBytes(void* data);
extern "C" int AllocationCounts(int selected);
extern "C" AllocationRecord* OpenRecord(int mode);
extern "C" void FreeRecord(AllocationRecord* record);
extern "C" int QueryRecord(AllocationRecord* record);
