// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryLocalTable.h"

#include <array>
#include <cassert>
#include <climits>
#include <pthread.h>

extern "C" int read_local_table(pthread_t owner, int selected);

namespace {

int submissions = 0;
int providerOutcome = 0;
std::array<unsigned char, 3> expectedMask{};

void expectSuccess(int selected, std::array<unsigned char, 3> mask, int outcome)
{
    expectedMask = mask;
    providerOutcome = outcome;
    submissions = 0;
    assert(read_local_table(pthread_self(), selected) == outcome);
    assert(submissions == 1);
}

}

extern "C" int Submit(Table* rows, int count)
{
    ++submissions;
    assert(rows != nullptr);
    assert(count == 2);
    assert(rows[0].kind == First);
    assert(rows[0].length == 3);
    assert(rows[0].bytes != nullptr);
    assert(rows[1].kind == Second);
    assert(rows[1].length == 2);
    assert(rows[1].bytes != nullptr);
    assert(rows[0].bytes != rows[1].bytes);

    for (int index = 0; index < rows[0].length; ++index)
        assert(rows[0].bytes[index] == expectedMask[index]);
    assert(rows[1].bytes[0] == 0);
    assert(rows[1].bytes[1] == 128);
    return providerOutcome;
}

int main()
{
    expectSuccess(23, {2, 2, 128}, 0);
    expectSuccess(0, {3, 2, 0}, 7);
    expectSuccess(9, {2, 2, 0}, -5);

    for (const int selected : {-1, 24, INT_MIN, INT_MAX}) {
        submissions = 0;
        assert(read_local_table(pthread_self(), selected) == -2);
        assert(submissions == 0);
    }

    // A rejected bit index must not leave stale local storage for the next call.
    expectSuccess(23, {2, 2, 128}, 0);
}
