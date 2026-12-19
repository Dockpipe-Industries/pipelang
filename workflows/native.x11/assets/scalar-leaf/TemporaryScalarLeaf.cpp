// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/native_host.hpp>
#include "ArithmeticCase.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string_view>

namespace native = pipelang::native_app_v19;
namespace model = pipelang::model;

extern "C" const native::HostedModel proof_scalar_leaf;

void writeOutcome(const native::HostedValueResult& result)
{
    if (result.is_success()) {
        std::cout << "success," << result.value().integer();
    } else if (result.is_cancelled()) {
        std::cout << "cancelled," << result.error();
    } else {
        std::cout << "failure," << result.error();
    }
    std::cout << '\n';
}

std::int64_t expectedTotal(std::int64_t seed)
{
    auto total = seed;
    for (std::int64_t index = 0; index < 9; ++index) {
        if (index == 3)
            continue;
        total += index;
        if (total > 30)
            break;
    }
    return total;
}

int main()
{
    auto binding = native::HostedInstance::bind(proof_scalar_leaf, {});
    assert(binding.is_success());

    // Every budget, including the exact success/exhaustion boundary, must match
    // the unoptimized debug profile. Reuse a scope to expose leaked failure state.
    for (std::size_t steps = 1; steps <= 256; ++steps) {
        model::TaskOptions options;
        options.evaluationStepsPerSegment = steps;
        model::TaskScope scope(options);
        for (const auto seed : {-4, 0, 25}) {
            const std::array<native::HostedCallArgument, 1> arguments{std::int64_t(seed)};
            auto result = binding.value().startMethod(scope, "Run", arguments).result();
            if (result.is_success())
                assert(result.value().integer() == expectedTotal(seed));
            else
                assert(result.is_failure() && result.error() == "source evaluation budget exceeded");
            std::cout << "loop," << steps << ',' << seed << ',';
            writeOutcome(result);
        }
        const std::array<native::HostedCallArgument, 1> arguments{std::int64_t(8)};
        auto empty = binding.value().startMethod(scope, "Empty", arguments).result();
        if (empty.is_success())
            assert(empty.value().integer() == 8);
        else
            assert(empty.is_failure() && empty.error() == "source evaluation budget exceeded");
        std::cout << "empty," << steps << ',';
        writeOutcome(empty);
    }

    model::TaskScope scope;
    constexpr auto minimum = std::numeric_limits<std::int64_t>::min();
    constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
    constexpr std::array cases{
        ArithmeticCase{0, 17, -5, 12, {}},
        ArithmeticCase{0, maximum, 1, 0, "integer addition overflow"},
        ArithmeticCase{0, minimum, -1, 0, "integer addition overflow"},
        ArithmeticCase{1, -17, -5, -12, {}},
        ArithmeticCase{1, maximum, -1, 0, "integer subtraction overflow"},
        ArithmeticCase{1, minimum, 1, 0, "integer subtraction overflow"},
        ArithmeticCase{2, -17, -5, 85, {}},
        ArithmeticCase{2, minimum, 1, minimum, {}},
        ArithmeticCase{2, 0, minimum, 0, {}},
        ArithmeticCase{2, maximum, 2, 0, "integer multiplication overflow"},
        ArithmeticCase{2, minimum, -1, 0, "integer multiplication overflow"},
        ArithmeticCase{3, -17, 5, -3, {}},
        ArithmeticCase{3, minimum, 1, minimum, {}},
        ArithmeticCase{3, 17, 0, 0, "integer division by zero"},
        ArithmeticCase{3, minimum, -1, 0, "integer division overflow"},
        ArithmeticCase{4, -17, 5, -2, {}},
        ArithmeticCase{4, 17, -5, 2, {}},
        ArithmeticCase{4, minimum, -1, 0, {}},
        ArithmeticCase{4, minimum, 1, 0, {}},
        ArithmeticCase{4, 17, 0, 0, "integer remainder by zero"}
    };
    for (const auto& arithmetic : cases) {
        const std::array<native::HostedCallArgument, 3> arguments{
            arithmetic.operation, arithmetic.left, arithmetic.right
        };
        auto result = binding.value().startMethod(scope, "Arithmetic", arguments).result();
        if (arithmetic.error.empty()) {
            assert(result.is_success() && result.value().integer() == arithmetic.expected);
        } else {
            assert(result.is_failure() && result.error() == arithmetic.error);
        }
        writeOutcome(result);
    }

    // The same source checkpoints must win over an arithmetic fault at every
    // insufficient budget; compare the complete outcomes between profiles.
    for (std::size_t steps = 1; steps <= 64; ++steps) {
        model::TaskOptions options;
        options.evaluationStepsPerSegment = steps;
        model::TaskScope bounded(options);
        for (const auto& arithmetic : cases) {
            const std::array<native::HostedCallArgument, 3> arguments{
                arithmetic.operation, arithmetic.left, arithmetic.right
            };
            auto result = binding.value().startMethod(bounded, "Arithmetic", arguments).result();
            if (result.is_success()) {
                assert(arithmetic.error.empty() && result.value().integer() == arithmetic.expected);
            } else {
                assert(result.is_failure() && (result.error() == "source evaluation budget exceeded" ||
                    (!arithmetic.error.empty() && result.error() == arithmetic.error)));
            }
            std::cout << "arithmetic," << steps << ',';
            writeOutcome(result);
        }
    }

    model::CancellationSource cancellation;
    cancellation.cancel();
    const std::array<native::HostedCallArgument, 1> zero{std::int64_t(0)};
    auto cancelled = binding.value().startMethod(scope, "Run", zero, cancellation.token()).result();
    assert(cancelled.is_cancelled());
    writeOutcome(cancelled);
}
