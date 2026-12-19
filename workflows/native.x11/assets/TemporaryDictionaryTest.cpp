// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native_dictionary.hpp>
#include <cassert>
#include <climits>
#include <pthread.h>

using Rows = pipelang::native::NativeDictionary<int, std::array<short, 3>>;
using Aliases = pipelang::native::NativeDictionary<int, int>;

extern "C" int read_dictionary(pthread_t owner, const Rows* rows, const Aliases* aliases, int key, int column);

int main()
{
    Rows rows{{INT_MAX, {SHRT_MIN, 0, SHRT_MAX}}};
    const Aliases aliases{{-7, INT_MAX}};
    const auto owner = pthread_self();

    assert(read_dictionary(owner, &rows, &aliases, INT_MAX, 0) == SHRT_MIN);
    assert(read_dictionary(owner, &rows, &aliases, -7, 2) == SHRT_MAX);
    assert(read_dictionary(owner, &rows, &aliases, 0, 1) == -2);
    assert(read_dictionary(owner, &rows, &aliases, -7, -1) == -2);
    assert(read_dictionary(owner, &rows, &aliases, -7, 3) == -2);
    assert(read_dictionary(owner, nullptr, &aliases, -7, 0) == -2);
    assert(read_dictionary(owner, &rows, nullptr, -7, 0) == -2);
    assert(rows.size() == 1 && aliases.size() == 1);

    rows.clear();
    assert(read_dictionary(owner, &rows, &aliases, -7, 0) == -2);
    rows.emplace(INT_MAX, std::array<short, 3>{42, 43, 44});
    assert(read_dictionary(owner, &rows, &aliases, -7, 0) == 42);
}
