// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <X11/Xlib.h>
#include <cassert>
#include <climits>
#include <pthread.h>

extern "C" int read_fixed_field(pthread_t owner, XClientMessageEvent* event, int index, unsigned long expected);

int main()
{
    XClientMessageEvent event{};
    event.data.l[0] = -1;
    event.data.l[4] = LONG_MAX;
    const auto owner = pthread_self();
    assert(read_fixed_field(owner, &event, 0, ULONG_MAX) == 0);
    assert(read_fixed_field(owner, &event, 4, LONG_MAX) == 0);
    assert(read_fixed_field(owner, &event, 1, 1) == 2);
    assert(read_fixed_field(owner, &event, -1, 0) == -2);
    assert(read_fixed_field(owner, &event, 5, 0) == -2);
    assert(read_fixed_field(owner, &event, INT_MAX, 0) == -2);
}
