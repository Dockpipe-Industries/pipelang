// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryIdentifierLease.h"

#include <climits>
#include <pthread.h>
#include <thread>

struct Owner {
    int calls = 0;
};

extern "C" int borrowed_identifier(pthread_t owner, Owner* parent, unsigned long identifier, int mode) noexcept;

extern "C" int Observe(Owner* parent, unsigned long identifier, Record* settings, int mode)
{
    if (!parent || !settings || identifier != ULONG_MAX || settings->marker != identifier || settings->count != 0)
        return -3;
    ++parent->calls;
    return mode;
}

int main()
{
    const auto thread = pthread_self();
    Owner parent;
    if (borrowed_identifier(thread, nullptr, ULONG_MAX, 1) != -2 ||
        borrowed_identifier(thread, &parent, 0, 2) != -2)
        return 1;

    int foreignStatus = 0;
    std::thread foreign([&] {
        foreignStatus = borrowed_identifier(thread, &parent, ULONG_MAX, 3);
    });
    foreign.join();
    if (foreignStatus != -1 || parent.calls != 0)
        return 2;

    if (borrowed_identifier(thread, &parent, ULONG_MAX, 23) != 23 ||
        borrowed_identifier(thread, &parent, ULONG_MAX, 0) != 0 || parent.calls != 2)
        return 3;
    return 0;
}
