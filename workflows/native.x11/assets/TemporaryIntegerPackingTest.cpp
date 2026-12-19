// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <cassert>
#include <climits>
#include <pthread.h>

extern "C" int pack_integer(pthread_t owner, int value, int amount) noexcept;

int main()
{
    static_assert(CHAR_BIT == 8 && sizeof(int) == 4);
    const auto thread = pthread_self();
    assert(pack_integer(thread, INT_MAX, 0) == INT_MAX);
    assert(pack_integer(thread, 255, 24) == 255);
    assert(pack_integer(thread, 257, 24) == 1);
    assert(pack_integer(thread, 1, 31) == 1);
    assert(pack_integer(thread, 1, 32) == -2);
    assert(pack_integer(thread, 1, INT_MAX) == -2);
    assert(pack_integer(thread, INT_MAX / 8, -1) == INT_MAX - 7);
    assert(pack_integer(thread, INT_MIN / 8, -1) == INT_MIN);
    assert(pack_integer(thread, INT_MAX / 8 + 1, -1) == -2);
    assert(pack_integer(thread, INT_MIN / 8 - 1, -1) == -2);
}
