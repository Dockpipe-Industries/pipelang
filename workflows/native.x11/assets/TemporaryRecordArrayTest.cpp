// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryRecordArray.h"

#include <pipelang/native_dictionary.hpp>
#include <cassert>
#include <climits>
#include <cstdint>
#include <pthread.h>
#include <thread>

using Output = pipelang::native::NativeDictionary<int, std::array<int, 2>>;

extern "C" int read_record_array(pthread_t owner, int outcome, Output* result);

namespace {

enum class Scenario {
    Success,
    AcquisitionDenied,
    NegativeRows,
    TooManyRows,
    NullItems,
    NegativeItems,
    TooManyItems,
    NullItem,
    MisalignedRows,
    MisalignedItem,
    UnsupportedTag,
    DuplicateKey,
    EmptyRows,
    EmptyItems
};

Scenario scenario = Scenario::Success;
int acquisitions = 0;
int releases = 0;
Parent* acquiredRecords = nullptr;

Base unsupported{99};
Derived first{Kind, INT_MIN, INT_MIN, INT_MAX};
Derived second{Kind, INT_MAX, -42, 42};
Base* items[3]{};
Parent rows[2]{};

Output originalOutput()
{
    return Output{{-77, {-13, 13}}};
}

void expectOutcome(Scenario selected, int requestedOutcome, int expectedOutcome,
    bool publishes, int expectedReleases)
{
    scenario = selected;
    acquisitions = 0;
    releases = 0;
    acquiredRecords = nullptr;
    Output result = originalOutput();

    assert(read_record_array(pthread_self(), requestedOutcome, &result) == expectedOutcome);
    assert(acquisitions == 1);
    assert(releases == expectedReleases);
    if (!publishes) {
        assert(result == originalOutput());
        return;
    }

    assert(!result.contains(-77));
    if (selected == Scenario::Success) {
        assert(result.size() == 2);
        assert((result.at(INT_MIN) == std::array<int, 2>{INT_MIN, INT_MAX}));
        assert((result.at(INT_MAX) == std::array<int, 2>{-42, 42}));
    } else {
        assert(result.empty());
    }
}

}

extern "C" Parent* Get(int* count)
{
    ++acquisitions;
    assert(count != nullptr);
    items[0] = &unsupported;
    items[1] = reinterpret_cast<Base*>(&first);
    items[2] = reinterpret_cast<Base*>(&second);
    rows[0] = Parent{3, items};
    rows[1] = Parent{0, nullptr};
    *count = 2;
    acquiredRecords = rows;

    switch (scenario) {
    case Scenario::AcquisitionDenied:
        *count = 0;
        acquiredRecords = nullptr;
        break;
    case Scenario::NegativeRows:
        *count = -1;
        break;
    case Scenario::TooManyRows:
        *count = 17;
        break;
    case Scenario::NullItems:
        rows[0].items = nullptr;
        break;
    case Scenario::NegativeItems:
        rows[0].count = -1;
        break;
    case Scenario::TooManyItems:
        rows[0].count = 9;
        break;
    case Scenario::NullItem:
        items[2] = nullptr;
        break;
    case Scenario::MisalignedRows:
        acquiredRecords = reinterpret_cast<Parent*>(reinterpret_cast<std::uintptr_t>(rows) + 1);
        break;
    case Scenario::MisalignedItem:
        items[2] = reinterpret_cast<Base*>(reinterpret_cast<std::uintptr_t>(&second) + 1);
        break;
    case Scenario::UnsupportedTag:
        rows[0].count = 1;
        break;
    case Scenario::DuplicateKey:
        items[2] = reinterpret_cast<Base*>(&first);
        break;
    case Scenario::EmptyRows:
        *count = 0;
        break;
    case Scenario::EmptyItems:
        rows[0].count = 0;
        rows[0].items = nullptr;
        break;
    case Scenario::Success:
        break;
    }
    return acquiredRecords;
}

extern "C" void Release(Parent* records)
{
    assert(records != nullptr);
    assert(records == acquiredRecords);
    ++releases;
    assert(releases == 1);
}

int main()
{
    expectOutcome(Scenario::Success, 0, 0, true, 1);
    expectOutcome(Scenario::Success, 5, 5, false, 1);
    expectOutcome(Scenario::AcquisitionDenied, 5, 5, false, 0);
    expectOutcome(Scenario::AcquisitionDenied, 0, 0, true, 0);
    expectOutcome(Scenario::UnsupportedTag, 0, 0, true, 1);
    expectOutcome(Scenario::EmptyRows, 0, 0, true, 1);
    expectOutcome(Scenario::EmptyItems, 0, 0, true, 1);

    for (const Scenario malformed : {Scenario::NegativeRows, Scenario::TooManyRows,
             Scenario::NullItems, Scenario::NegativeItems, Scenario::TooManyItems,
             Scenario::NullItem, Scenario::MisalignedRows, Scenario::MisalignedItem,
             Scenario::DuplicateKey}) {
        expectOutcome(malformed, 0, -2, false, 1);
    }

    acquisitions = 0;
    releases = 0;
    assert(read_record_array(pthread_self(), 0, nullptr) == -2);
    assert(acquisitions == 0);
    assert(releases == 0);

    Output unchanged = originalOutput();
    const auto owner = pthread_self();
    int wrongThreadOutcome = 0;
    std::thread otherThread([&] {
        wrongThreadOutcome = read_record_array(owner, 0, &unchanged);
    });
    otherThread.join();
    assert(wrongThreadOutcome == -1);
    assert(unchanged == originalOutput());
    assert(acquisitions == 0);
    assert(releases == 0);

    // A failed publication must not poison subsequent calls or retain native records.
    expectOutcome(Scenario::Success, 0, 0, true, 1);
}
