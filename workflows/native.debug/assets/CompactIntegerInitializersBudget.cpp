// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "native_app_execution.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace native = pipelang::native_app_v19;
namespace model = pipelang::model;
using Completion = model::Result<void>;

namespace {

struct Case {
    std::int64_t input;
    std::int64_t expected;
    std::string_view failure;
};

std::pair<Completion, std::int64_t> invoke(std::int64_t input, std::size_t budget)
{
    model::TaskOptions options;
    options.evaluationStepsPerSegment = budget;
    model::TaskScope scope(options);
    native::Argument argument{};
    argument.integer = input;
    std::uint64_t waits = 0;
    std::int64_t value = 0;
    const auto project = [](void* destination, const std::uint64_t* payload, const native::NativeLists&) {
        std::memcpy(destination, payload, sizeof(std::int64_t));
    };
    const auto task = scope.start<Completion>([&](model::CancellationToken cancellation) {
        return native::runNative(scope, pipelang_native_v19_entry, nullptr, &argument,
                                 std::move(cancellation), waits, project, &value);
    });
    if (!task.completed() || waits != 0)
        throw std::runtime_error("integer initializer case unexpectedly suspended");
    return {task.result(), value};
}

std::size_t requiredSteps(const Case& test)
{
    for (std::size_t budget = 1; budget <= 256; ++budget) {
        const auto [result, value] = invoke(test.input, budget);
        if (result.is_failure() && result.error() == "source evaluation budget exceeded")
            continue;
        const bool matches = test.failure.empty()
            ? result.is_success() && value == test.expected
            : result.is_failure() && result.error() == test.failure;
        if (!matches)
            throw std::runtime_error("unexpected result at the integer initializer budget boundary");
        return budget;
    }
    throw std::runtime_error("integer initializer case exceeded the proof's budget bound");
}

}

int main()
{
    try {
        constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
        const std::array cases{
            Case{137, 10, {}},
            Case{-137, -10, {}},
            Case{42, 43, {}},
            Case{maximum, 41, {}},
            Case{maximum - 1, 0, "integer addition overflow"},
            Case{3074457345618258603, 0, "integer multiplication overflow"}
        };
        for (const auto& test : cases)
            std::cout << test.input << '\t' << requiredSteps(test) << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
