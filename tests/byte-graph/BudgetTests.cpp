// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/byte_graph.hpp>
#include <pipelang/model/task.hpp>
#include "NativeBytes.hpp"
#include "SharedByteStorage.hpp"

#include <cassert>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using pipelang::model::ByteGraphBudget;
using pipelang::native_app_v19::NativeBytes;
using pipelang::native_app_v19::SharedByteStorage;

namespace {
constexpr std::size_t mib = 1024 * 1024;

void reservations()
{
    assert(ByteGraphBudget::reservedBytes() == 0);
    assert(ByteGraphBudget::reserve(0).is_failure());
    assert(ByteGraphBudget::reserve(ByteGraphBudget::maximumReservationBytes + 1).is_failure());
    std::shared_ptr<const void> allocation;
    {
        auto selected = ByteGraphBudget::reserve(ByteGraphBudget::maximumReservationBytes);
        assert(selected.is_success());
        allocation = selected.value().retain(17);
        assert(selected.value().retainedBytes() == 17);
        assert(ByteGraphBudget::reserve(1).is_failure());
        try {
            pipelang::model::TaskOptions options;
            options.byteGraphBytes = 1;
            pipelang::model::TaskScope refused(options);
            assert(false);
        } catch (const pipelang::model::ExecutionFailure& failure) {
            assert(std::string(failure.what()).find("aggregate reservation") != std::string::npos);
        }
        auto alias = allocation;
        assert(selected.value().retainedBytes() == 17);
        alias.reset();
    }
    assert(ByteGraphBudget::reservedBytes() == ByteGraphBudget::maximumReservationBytes);
    std::thread worker([owned = std::move(allocation)]() mutable { owned.reset(); });
    worker.join();
    assert(ByteGraphBudget::reservedBytes() == 0);
}

void aliases()
{
    auto selected = ByteGraphBudget::reserve(2 * mib);
    assert(selected.is_success());
    auto budget = selected.value();
    auto original = std::make_shared<const std::string>(mib, '\0');
    auto first = SharedByteStorage::retain(*original, budget, original);
    auto second = SharedByteStorage::retain(*original, budget);
    assert(first.get() == second.get());
    assert(first.get() == original.get());
    assert(budget.retainedBytes() == mib);
    std::thread reader([&] {
        auto foreign = SharedByteStorage::retain(*original, budget);
        assert(foreign.get() == first.get());
        assert(foreign->size() == mib && (*foreign)[mib - 1] == '\0');
        assert(budget.retainedBytes() == mib);
    });
    reader.join();
    original.reset();
    assert(first->size() == mib);
    first.reset();
    assert(budget.retainedBytes() == mib);
    second.reset();
    assert(budget.retainedBytes() == 0);
    std::string temporary(mib, 'x');
    auto copied = SharedByteStorage::retain(temporary, budget);
    auto copiedAlias = SharedByteStorage::retain(*copied, budget);
    assert(copied.get() == copiedAlias.get());
    assert(budget.retainedBytes() == mib);
    copied.reset();
    copiedAlias.reset();
    assert(budget.retainedBytes() == 0);
    std::string mutableInput(1, 'a');
    auto beforeMutation = SharedByteStorage::retain(mutableInput, budget);
    mutableInput[0] = 'b';
    auto afterMutation = SharedByteStorage::retain(mutableInput, budget);
    assert(*beforeMutation == "a" && *afterMutation == "b");
    beforeMutation.reset();
    afterMutation.reset();
    assert(budget.retainedBytes() == 0);
    auto refused = budget.retain(2 * mib);
    try {
        budget.retain(1);
        assert(false);
    } catch (const pipelang::model::EvaluationLimitFailure&) {
    }
    assert(budget.retainedBytes() == 2 * mib);
    refused.reset();
    assert(budget.retainedBytes() == 0);
}

void arenas()
{
    {
        NativeBytes ordinary;
        for (int index = 0; index < 32; ++index) {
            NativeBytes::Input input(ordinary);
            auto bytes = input.prepare(mib);
            bytes.front() = static_cast<std::uint8_t>(index);
            input.commit(mib);
        }
        try {
            NativeBytes::Input input(ordinary);
            input.prepare(mib);
            assert(false);
        } catch (const pipelang::model::EvaluationLimitFailure&) {
        }
    }
    auto selected = ByteGraphBudget::reserve(64 * mib);
    assert(selected.is_success());
    auto budget = selected.value();
    {
        NativeBytes larger(budget);
        for (int index = 0; index < 33; ++index) {
            NativeBytes::Input input(larger);
            auto bytes = input.prepare(mib);
            bytes.back() = static_cast<std::uint8_t>(index);
            const auto view = input.commit(mib);
            assert(larger.at(view, mib - 1) == index);
            if (index >= 16)
                assert(larger.needsCollection());
        }
        assert(budget.retainedBytes() == 33 * mib);
        try {
            NativeBytes::Input input(larger);
            input.prepare(mib + 1);
            assert(false);
        } catch (const pipelang::model::ExecutionFailure&) {
        }
        assert(budget.retainedBytes() == 33 * mib);
        larger.restore(0);
        assert(budget.retainedBytes() == 0);
    }
    assert(budget.retainedBytes() == 0);
}
}

int main()
{
    reservations();
    {
        pipelang::model::TaskScope ordinary;
        assert(!ordinary.byteGraphBudget().selected());
        pipelang::model::TaskOptions options;
        options.byteGraphBytes = 64 * mib;
        pipelang::model::TaskScope selected(options);
        assert(selected.byteGraphBudget().maximumBytes() == 64 * mib);
        assert(selected.byteGraphBudget().selected());
        assert(ByteGraphBudget::reservedBytes() == 64 * mib);
    }
    aliases();
    arenas();
    assert(ByteGraphBudget::reservedBytes() == 0);
    std::cout << "Byte graph defaults, reservations, aliasing and retirement passed\n";
}
