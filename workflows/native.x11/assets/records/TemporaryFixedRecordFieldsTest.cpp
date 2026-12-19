// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryFixedRecordFields.h"
#include <cassert>
#include <pthread.h>
#include <initializer_list>
extern "C" int read_memory(pthread_t, int, unsigned int*, int*) noexcept;
extern "C" void queryMemory(MemoryProperties* properties)
{
    properties->count = 32;
    for (unsigned int index = 0; index < 32; ++index)
        properties->memoryTypes[index] = {index + 100, MemoryDevice};
}
int main()
{
    for (int index : {0, 31}) {
        unsigned int flags = 0;
        int kind = 0;
        assert(read_memory(pthread_self(), index, &flags, &kind) == 0);
        assert(flags == static_cast<unsigned int>(index + 100));
        assert(kind == MemoryDevice);
    }
    for (int index : {-1, 32}) {
        unsigned int flags = 999;
        int kind = 888;
        assert(read_memory(pthread_self(), index, &flags, &kind) != 0);
        assert(flags == 999);
        assert(kind == 888);
    }
}
