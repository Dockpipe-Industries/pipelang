// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryCounter.h"

#include <cstdlib>
#include <cstring>
#include <limits>
#include <unistd.h>

struct ProofCounter {
    int initial;
    int current;
    const char* label = nullptr;
};

namespace {
ProofCounter counter{};
int closes = 0;
bool live = false;

void verify(ProofCounter* handle)
{
    if (!live || handle != &counter)
        std::abort();
}
}

extern "C" ProofCounter* CounterOpen(int initial)
{
    if (live || initial < 0 || initial > 1000)
        return nullptr;
    if (initial == 900) {
        const char ready = 'r';
        if (write(9, &ready, 1) != 1)
            std::abort();
    }
    if (initial == 1 && std::atexit([] {
            if (live || closes != 3)
                std::abort();
        }) != 0)
        std::abort();
    counter = {initial, initial};
    live = true;
    return &counter;
}

extern "C" void CounterClose(ProofCounter* handle)
{
    verify(handle);
    live = false;
    ++closes;
}

extern "C" int CounterInitial(ProofCounter* handle)
{
    verify(handle);
    return handle->initial;
}

extern "C" int CounterRead(ProofCounter* handle)
{
    verify(handle);
    if (handle->current == std::numeric_limits<int>::max())
        std::abort();
    return ++handle->current;
}

extern "C" int CounterCloses()
{
    return closes;
}

extern "C" void CounterWait()
{
    usleep(1000);
}

extern "C" const char* CounterLabel(int mode)
{
    if (mode < 0)
        return nullptr;
    if (mode == 0)
        return "";
    return "abc";
}

extern "C" ProofCounter* CounterFind(int initial)
{
    if (!live || counter.initial != initial)
        return nullptr;
    return &counter;
}

extern "C" unsigned int CounterFlags(int mode)
{
    if (mode == 2)
        return 0x80000000U;
    return 0x7fffffffU;
}

extern "C" int CounterTextInputs(const char* optional, const char* label, const char* empty)
{
    if (optional || !label || !empty || *empty)
        return 1;
    return std::strcmp(label, "Δ\"\\7");
}

extern "C" ProofCounter* CounterConnect(const char* label, int initial)
{
    if (label && std::strcmp(label, "primary") != 0)
        return nullptr;
    auto* handle = CounterOpen(initial);
    if (handle)
        handle->label = label;
    return handle;
}

extern "C" int CounterFinish(ProofCounter* handle)
{
    // A resource can consult the acquisition string until release, even
    // after the original invocation and its packet have gone away.
    if (handle->label && std::strcmp(handle->label, "primary") != 0)
        std::abort();
    const auto status = CounterInitial(handle) - 20;
    CounterClose(handle);
    return status;
}

namespace {
ProofReading readings[] = {{-2, 3}, {4, 5}};
bool reading = false;
}

extern "C" ProofReading* CounterReadings(int* count)
{
    if (reading)
        std::abort();
    reading = true;
    *count = 2;
    return readings;
}

extern "C" void CounterFreeReadings(ProofReading* rows)
{
    if (!reading || rows != readings)
        std::abort();
    reading = false;
}
