// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryAllocatedOutput.h"

#include <climits>
#include <cstdlib>
#include <set>

namespace {

std::set<void*> allocations;
std::set<AllocationRecord*> records;
int acquired = 0;
int released = 0;
int attempts = 0;
int recordsAcquired = 0;
int recordsReleased = 0;

void require(bool condition)
{
    if (!condition)
        std::abort();
}

struct ShutdownWitness {
    ~ShutdownWitness()
    {
        require(allocations.empty() && records.empty());
        require(acquired == released && recordsAcquired == recordsReleased);
    }
};

ShutdownWitness shutdownWitness;

}

extern "C" int AllocateWords(int mode, unsigned long* count, unsigned char** data)
{
    require(count != nullptr && data != nullptr && *count == 0 && *data == nullptr);
    ++attempts;
    if (mode == 3) {
        *count = 1;
        return 0;
    }
    if (mode == 6 || mode == 8) {
        *count = 0;
        return mode == 8 ? 9 : 0;
    }
    auto* words = static_cast<unsigned long*>(std::malloc(4 * sizeof(unsigned long)));
    require(words != nullptr);
    words[0] = ULONG_MAX;
    words[1] = 0;
    words[2] = 1;
    words[3] = ULONG_MAX / 2 + 1;
    require(allocations.insert(words).second);
    ++acquired;
    *data = reinterpret_cast<unsigned char*>(words);
    *count = 4;
    if (mode == 4)
        *count = 5;
    if (mode == 5)
        *count = ULONG_MAX;
    if (mode == 7)
        *count = 0;
    return mode == 2 ? 9 : 0;
}

extern "C" void ReleaseBytes(void* data)
{
    require(data != nullptr && allocations.erase(data) == 1);
    ++released;
    std::free(data);
}

extern "C" AllocationRecord* OpenRecord(int mode)
{
    if (mode == 2)
        return nullptr;
    auto* record = new AllocationRecord{42};
    require(records.insert(record).second);
    ++recordsAcquired;
    return record;
}

extern "C" void FreeRecord(AllocationRecord* record)
{
    require(record != nullptr && records.erase(record) == 1);
    ++recordsReleased;
    delete record;
}

extern "C" int QueryRecord(AllocationRecord* record)
{
    require(record != nullptr && records.contains(record));
    return record->value;
}

extern "C" int AllocationCounts(int selected)
{
    if (selected == 0)
        return acquired;
    if (selected == 1)
        return released;
    if (selected == 2)
        return static_cast<int>(allocations.size());
    if (selected == 3)
        return attempts;
    if (selected == 4)
        return recordsAcquired;
    if (selected == 5)
        return recordsReleased;
    if (selected == 6)
        return static_cast<int>(records.size());
    std::abort();
}
