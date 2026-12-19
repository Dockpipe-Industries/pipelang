// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryValueContext.h"
#include "TemporaryNestedContext.h"
#include <bit>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <limits>
#include <thread>
#include <type_traits>

static_assert(std::is_nothrow_default_constructible_v<TemporaryValueContext>);
static_assert(std::is_copy_constructible_v<TemporaryValueContext>);
static_assert(std::is_nothrow_move_constructible_v<TemporaryValueContext>);

int main()
{
    TemporaryValueContext alias;
    double weight = .75;
    assert(alias.Append(1, weight, &weight) && weight == .75);
    assert(alias.cells().front().weight == .75);
    assert(!alias.Append(2, .5, alias.firstWeight()));
    assert(alias.cells().size() == 1 && alias.cells().front().weight == .75);

    TemporaryValueContext value;
    double accepted = 99;
    assert(value.Append(3, .25, &accepted) && accepted == .25);
    assert(value.cells().size() == 1 && value.total() == 3 && value.error().empty());
    const auto* storage = value.cells().data();
    assert(value.NoChange() && value.cells().data() == storage);
    const auto saved = value;
    const auto* stable = &value.cells();
    assert(!value.Append(-1, 1, &accepted) && accepted == 0);
    assert(value.error() == "Context input is invalid" && value.cells() == saved.cells());
    assert(!value.Append(4, std::numeric_limits<double>::infinity(), &accepted) && accepted == 0);
    assert(value.cells() == saved.cells() && value.total() == saved.total());
    pipelang::model::CancellationSource cancelled;
    cancelled.cancel();
    assert(!value.AppendToken(4, 1, cancelled.token(), &accepted) && accepted == 0);
    assert(value.error() == "Context operation was cancelled" && value.cells() == saved.cells());
    assert(!value.BadCount(&accepted) && accepted == 0);
    assert(value.error() == "value context sequence count outside capacity" && value.cells() == saved.cells());
    assert(!value.BadInteger(&accepted) && accepted == 0);
    assert(value.error() == "value context integer conversion outside native range" && value.cells() == saved.cells());
    int integerOutput = 99;
    assert(!value.BadOutput(&integerOutput) && integerOutput == 0);
    assert(value.error() == "value context integer conversion outside native range");
    assert(value.cells() == saved.cells() && value.total() == saved.total());
    assert(value.Append(5, -.125, nullptr));
    assert(&value.cells() == stable && value.total() == 8 && value.error().empty());
    assert(saved.cells().size() == 1 && saved.total() == 3);
    std::thread worker([&] { assert(value.Append(7, .5, &accepted)); });
    worker.join();
    assert(value.cells().size() == 3 && value.total() == 15);
    assert(value.Append(9, 0, &accepted));
    const auto full = value.cells();
    assert(!value.Append(11, 1, &accepted) && accepted == 0 && value.error() == "Context is full");
    assert(value.cells() == full && value.total() == 24);
    TemporaryValueContext::Batch oversized;
    oversized.cells.resize(5);
    assert(!value.Replace(oversized) && value.error() == "Context replacement exceeds capacity");
    assert(value.cells() == full && value.total() == 24);
    const TemporaryValueContext::Batch dense{{{15, .25}, {16, .5}, {17, .75}, {18, 1.0}}, 66};
    assert(value.Replace(dense) && value.cells() == dense.cells && value.total() == 66);
    const auto* updatedStorage = value.cells().data();
    auto sparse = dense;
    sparse.cells[1].weight = -0.0;
    assert(value.Replace(sparse) && value.cells().data() == updatedStorage);
    assert(std::bit_cast<std::uint64_t>(value.cells()[1].weight) == 0x8000000000000000ULL);
    assert(value.cells() == sparse.cells && value.total() == 66);
    const TemporaryValueContext::Batch replacement{{{12, -.25}, {13, .125}}, 25};
    assert(value.Replace(replacement) && value.total() == 25 && value.cells() == replacement.cells);
    assert(value.Clear() && value.cells().empty() && value.total() == 0 && value.error().empty());
    assert(value.Effect(17, .75, &accepted) && accepted == .75 && value.total() == 17);
    constexpr std::uint64_t nanBits = 0x7ff8000000000042ULL;
    const TemporaryValueContext::Batch floatingBits{
        {{1, -0.0}, {2, std::bit_cast<double>(nanBits)}}, 3};
    assert(value.Replace(floatingBits));
    const auto* floatingStorage = value.cells().data();
    assert(value.NoChange() && value.cells().data() == floatingStorage);
    assert(std::bit_cast<std::uint64_t>(value.cells()[0].weight) == 0x8000000000000000ULL);
    assert(std::bit_cast<std::uint64_t>(value.cells()[1].weight) == nanBits);
    TemporaryNestedContext nested;
    assert(nested.Append(3, .25) && nested.Append(4, -.5));
    assert(nested.group().total == 7 && nested.mirror() == std::vector<int>({3, 4}));
    const auto original = nested;
    nested.CorruptMirrorForFixture();
    assert(!nested.Append(5, 1) && nested.error() == "value context sequences disagree on logical count");
    assert(nested.group().cells == original.group().cells && nested.group().total == original.group().total);
    std::cout << "No-port value context preserves staged publication, errors, width checks, copies and invoking-thread use\n";
}
