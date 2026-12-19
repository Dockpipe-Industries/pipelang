// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryPair.h"

#include <climits>
#include <cstddef>
#include <cstdlib>
#include <cstring>

struct PairOwner {
    int mode = 0;
};

namespace {

PairOwner owner;
bool parentLive = false;
bool childLive = false;
bool expectAbandoned = false;
int trace = 0;
int nameCalls = 0;
unsigned int lastFrameMode = 0;

void require(bool condition)
{
    if (!condition)
        std::abort();
}

struct ShutdownWitness {
    ~ShutdownWitness()
    {
        require(!parentLive && !childLive);
        if (expectAbandoned)
            require(trace == 1234);
        if (owner.mode == 10)
            require(trace == 1254);
    }
};

ShutdownWitness shutdownWitness;

}

extern "C" PairOwner* ParentOpen(int mode)
{
    require(!parentLive && !childLive);
    trace = 1;
    nameCalls = 0;
    if (mode == 1)
        return nullptr;
    owner.mode = mode;
    parentLive = true;
    expectAbandoned = mode == 9;
    return &owner;
}

extern "C" int ParentClose(PairOwner* value)
{
    require(value == &owner && parentLive && !childLive);
    trace = trace * 10 + 4;
    parentLive = false;
    return -5;
}

extern "C" unsigned long ChildAcquire(PairOwner* value, int mode)
{
    require(value == &owner && parentLive && !childLive && owner.mode == mode);
    trace = trace * 10 + 2;
    if (mode == 2)
        return 0;
    childLive = true;
    return ULONG_MAX;
}

extern "C" int ChildClose(PairOwner* value, unsigned long child)
{
    require(value == &owner && parentLive && childLive && child == ULONG_MAX);
    trace = trace * 10 + 3;
    childLive = false;
    return -3;
}

extern "C" int PairUse(PairOwner* value, unsigned long child)
{
    require(value == &owner && parentLive && childLive && child == ULONG_MAX);
    return 42;
}

extern "C" int PairTrace()
{
    return trace;
}

extern "C" unsigned long PairWord(PairOwner* value, int mode)
{
    require(value == &owner && parentLive && childLive);
    return mode == 1 ? ULONG_MAX : static_cast<unsigned long>(UINT_MAX);
}

extern "C" unsigned long PairIdentifier(PairOwner* value)
{
    require(value == &owner && parentLive && childLive);
    return ULONG_MAX;
}

extern "C" long PairFlags(PairOwner* value)
{
    require(value == &owner && parentLive && childLive);
    return PairHighMask | PairLowMask;
}

extern "C" int PairFill(PairOwner* value, unsigned int mode, unsigned int word, char* buffer, int capacity)
{
    require(value == &owner && parentLive && childLive);
    require(mode == 0 || mode == 3 || mode == static_cast<unsigned int>(INT_MAX));
    lastFrameMode = mode;
    require(word == UINT_MAX && buffer != nullptr && capacity == 4);
    const unsigned char expected[4] = {0, 127, 128, 255};
    std::memcpy(buffer, expected, sizeof(expected));
    return 4;
}

extern "C" int PairSetName(PairOwner* value, unsigned long child, const char* name)
{
    require(value == &owner && parentLive && childLive && child == ULONG_MAX);
    require(name != nullptr);
    ++nameCalls;
    if (name[0] == '\0')
        return 7;
    // Every other valid fixture passes the same multibyte UTF-8 title.
    require(std::strcmp(name, "caf\xc3\xa9") == 0);
    return 42;
}

extern "C" int PairNameCalls()
{
    return nameCalls;
}

extern "C" void PairDestroyChild(PairOwner* value, unsigned long child, int command)
{
    require(value == &owner && parentLive && childLive && child == ULONG_MAX);
    require(command == 23);
    // The external system retired the child; a subsequent ChildClose is invalid.
    trace = trace * 10 + 5;
    childLive = false;
}

static_assert(sizeof(PairNested) == 48 && alignof(PairNested) == 8);
static_assert(offsetof(PairNested, child) == 0 && offsetof(PairNested, data) == 8);
static_assert(sizeof(PairOuter) == 56 && alignof(PairOuter) == 8);
static_assert(offsetof(PairOuter, nested) == 8);
static_assert(offsetof(PairOuter, nested) + offsetof(PairNested, data) == 16);

extern "C" int PairBind(PairOwner* value, PairOuter* record)
{
    require(value == &owner && parentLive && childLive && record != nullptr);
    require(record->marker == 0 && record->nested.child == ULONG_MAX);
    require(record->nested.data.l[0] == lastFrameMode && record->nested.data.l[1] == -7);
    require(record->nested.data.l[2] == 0 && record->nested.data.l[3] == INT_MAX);
    require(record->nested.data.l[4] == 17);
    // Every write is confined to the compiler's temporary call copy.
    record->marker = ULONG_MAX;
    record->nested.child = 0;
    for (auto& word : record->nested.data.l)
        word = LONG_MIN;
    return 0;
}

extern "C" int PairHints(PairOwner* value, const unsigned char* elements, int count)
{
    require(value == &owner && parentLive && childLive && elements != nullptr && count == 5);
    // The foreign ABI exposes bytes; memcpy preserves alignment and scalar bits.
    unsigned long hints[5]{};
    std::memcpy(hints, elements, sizeof(hints));
    require(hints[0] == 0 && hints[1] == PairHint && hints[2] == 0);
    require(hints[3] == PairWideHint && hints[4] == PairHint);
    return 0;
}

struct Binding {
    int mode;
};
struct Attachment {
    const char* label = nullptr;
    unsigned count = 0;
    const char* const* features = nullptr;
};

namespace {
Binding binding;
Attachment attached;
bool bindingLive = false;
bool attachedLive = false;
}

extern "C" int NewBinding(int mode, Binding** output)
{
    require(!bindingLive && !*output);
    bindingLive = true;
    binding.mode = mode;
    *output = &binding;
    return 0;
}

extern "C" void FreeBinding(Binding* value)
{
    require(value == &binding && bindingLive && !attachedLive);
    bindingLive = false;
}

static void verifyNames(const Attachment& item)
{
    require(item.label && std::strcmp(item.label, "retained title") == 0);
    require(item.features && (item.count == 3 || item.count == 4095));
    require(std::strcmp(item.features[0], "café") == 0);
    for (unsigned index = 1; index + 1 < item.count; ++index)
        require(std::strcmp(item.features[index], "") == 0);
    require(std::strcmp(item.features[item.count - 1], "last") == 0);
}

extern "C" int Attach(Binding* value, const BindingRequest* request, Attachment** output)
{
    require(value == &binding && bindingLive && !attachedLive && !*output);
    require(PairUse(request->parent, request->identifier) == 42);
    if (value->mode == 2) {
        require(request->label && std::strcmp(request->label, "retained title") == 0);
        attached.label = request->label;
    } else if (value->mode == 3) {
        attached = {request->label, request->count, request->features};
        verifyNames(attached);
    } else if (value->mode != 0) {
        return 7;
    }
    *output = &attached;
    attachedLive = true;
    return 0;
}

extern "C" void Detach(Binding* value, Attachment* attachment)
{
    require(value == &binding && attachment == &attached && attachedLive);
    if (value->mode == 2) {
        require(attached.label && std::strcmp(attached.label, "retained title") == 0);
        attached.label = nullptr;
    } else if (value->mode == 3) {
        verifyNames(attached);
        attached = {};
    }
    attachedLive = false;
}
