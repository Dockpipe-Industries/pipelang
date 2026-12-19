// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryChild.h"
#include <cassert>
#include <pthread.h>

struct Parent {};
struct Child {};

namespace {
Parent owner;
Parent source;
Child child;
unsigned released = 0;
}

extern "C" int Create(Parent* parent, const Request* request, const Allocator* allocator, Child** out)
{
    assert(parent == &owner && request->source == &source && !allocator);
    *out = &child;
    return request->mode;
}

extern "C" void Destroy(Parent* parent, Child* item, const Allocator* allocator)
{
    assert(parent == &owner && item == &child && !allocator);
    ++released;
}

extern "C" int child_lifetime(pthread_t, Parent*, Parent*, int) noexcept;

int main()
{
    assert(child_lifetime(pthread_self(), &owner, &source, 3) == 3);
    assert(released == 0);
    assert(child_lifetime(pthread_self(), &owner, &source, 0) == 0);
    assert(released == 1);
}
