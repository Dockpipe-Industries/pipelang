// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryDependentOutput.h"

#include <array>
#include <cassert>
#include <cstdlib>

struct Parent {
    bool open = false;
};
struct Child {
    bool open = false;
    int identifier = 0;
};

namespace {
Parent parent;
std::array<Child, 4> children;
int parentCloses = 0;
int childDestroys = 0;
int activeChildren = 0;
int trace = 0;
int parentReads = 0;
bool registeredExit = false;
bool expectReverseExit = false;

void verifyExit()
{
    assert(!parent.open && activeChildren == 0);
    if (expectReverseExit)
        assert(trace == 219);
}
}

extern "C" int OpenParent(int mode, Parent** output)
{
    assert(!parent.open && output && !*output && activeChildren == 0);
    if (!registeredExit) {
        assert(std::atexit(verifyExit) == 0);
        registeredExit = true;
    }
    if (mode == 1)
        return 5;
    parent.open = true;
    *output = &parent;
    return 0;
}

extern "C" int CloseParent(Parent* value)
{
    assert(value == &parent && parent.open && activeChildren == 0);
    parent.open = false;
    ++parentCloses;
    trace = trace * 10 + 9;
    return 0;
}

extern "C" int Create(Parent* value, const Request* request, const Allocator* allocator, Child** output)
{
    assert(value == &parent && parent.open && request && !allocator && output && !*output);
    if (request->mode == 1)
        return 7;
    if (request->mode == 3)
        return 0;
    for (std::size_t index = 0; index < children.size(); ++index) {
        auto& child = children[index];
        if (!child.open) {
            child.open = true;
            child.identifier = static_cast<int>(index) + 1;
            ++activeChildren;
            *output = &child;
            return 0;
        }
    }
    return 8;
}

extern "C" void Destroy(Parent* value, Child* child, const Allocator* allocator)
{
    // The actual parent registry retention must survive the complete provider
    // cleanup. No fake registry or child-to-parent ownership transfer is used.
    assert(value == &parent && parent.open && child && child->open && !allocator);
    trace = trace * 10 + child->identifier;
    child->open = false;
    --activeChildren;
    ++childDestroys;
    assert(parent.open);
}

extern "C" int InspectChild(Parent* value, Child* child)
{
    assert(value == &parent && parent.open && child && child->open);
    return 40 + child->identifier;
}

extern "C" int InspectParent(Parent* value)
{
    // Direct parent frames must be rejected before entering the provider while
    // any dependent child is live.
    assert(value == &parent && parent.open && activeChildren == 0);
    ++parentReads;
    return 42;
}

extern "C" int DependentStats(int field)
{
    switch (field) {
    case 0:
        return parentCloses;
    case 1:
        return childDestroys;
    case 2:
        return activeChildren;
    case 3:
        return trace;
    case 4:
        return parent.open ? 1 : 0;
    case 5:
        return parentReads;
    case 8:
        trace = 0;
        return 0;
    case 9:
        expectReverseExit = true;
        return 0;
    default:
        std::abort();
    }
}
