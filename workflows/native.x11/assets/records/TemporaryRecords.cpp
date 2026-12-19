// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Records.h"
#include <cassert>
#include <pthread.h>

extern "C" int read_rows(pthread_t, unsigned, int, unsigned*, int*) noexcept;

extern "C" int read_void_rows(pthread_t, unsigned, int, unsigned*) noexcept;
extern "C" int refill_rows(pthread_t, unsigned*) noexcept;

namespace {
bool refill = false;
unsigned calls = 0;
unsigned reported = 2;
int status = 0;
}

extern "C" int queryRows(unsigned* count, Row* rows)
{
    ++calls;
    if (refill && !rows) {
        assert(*count == 0);
        *count = 2;
        return 0;
    }
    assert(count && rows && *count <= 2);
    for (unsigned index = 0; index < *count; ++index) {
        assert(rows[index].revision == 0);
        rows[index].revision = index + 40;
        rows[index].label[1] = static_cast<char>(0xfe);
    }
    *count = reported;
    if (refill && calls == 3)
        return 5;
    return status;
}

extern "C" void listRows(unsigned* count, Row* rows)
{
    ++calls;
    if (!rows) {
        *count = 2;
        return;
    }
    assert(*count <= 2);
    for (unsigned index = 0; index < *count; ++index)
        rows[index].revision = index + 55;
    *count = reported;
}

extern "C" int read_kind(pthread_t, int, int*) noexcept;

extern "C" int fetchKinds(unsigned* count, EnumRow* rows)
{
    assert(*count == 2);
    rows[0].kind = Ready;
    rows[1].kind = TooLarge;
    *count = reported;
    return status;
}

void verifyEnumRows()
{
    const auto owner = pthread_self();
    int value = 0;
    assert(read_kind(owner, 0, &value) == 0);
    assert(value == 7);
    assert(read_kind(owner, 1, &value) == -2);
    assert(value == 7);
    reported = 0;
    assert(read_kind(owner, 0, &value) == -2);
    assert(value == 7);
    reported = 2;
    status = 5;
    assert(read_kind(owner, 0, &value) == 5);
    assert(value == 7);
    status = 0;
}

int main()
{
    verifyEnumRows();
    unsigned revision = 0;
    int character = 0;
    const auto owner = pthread_self();
    assert(read_rows(owner, 2, 1, &revision, &character) == 0);
    assert(revision == 41 && character == 254 && calls == 1);

    revision = 17;
    character = 4;
    assert(read_rows(owner, 3, 0, &revision, &character) == -2);
    assert(calls == 1);
    assert(read_rows(owner, 1, 0, &revision, &character) == -2);
    reported = 1;
    assert(read_rows(owner, 2, 1, &revision, &character) == -2);
    assert(read_rows(owner, 2, -1, &revision, &character) == -2);
    status = 5;
    assert(read_rows(owner, 2, 0, &revision, &character) == 5);
    status = -4;
    assert(read_rows(owner, 2, 0, &revision, &character) == -4);
    assert(revision == 17 && character == 4 && calls == 6);

    refill = true;
    calls = 0;
    status = 0;
    reported = 2;
    assert(refill_rows(owner, &revision) == -2);
    assert(revision == 17 && calls == 3);

    calls = 0;
    assert(read_void_rows(owner, 2, 1, &revision) == 0);
    assert(revision == 56 && calls == 2);
    reported = 1;
    assert(read_void_rows(owner, 2, 1, &revision) == -2);
    assert(revision == 56 && calls == 4);
    reported = 2;
    assert(read_void_rows(owner, 1, 0, &revision) == -2);
    assert(revision == 56 && calls == 6);
    assert(read_void_rows(owner, 3, 0, &revision) == -2);
    assert(revision == 56 && calls == 7);
}
