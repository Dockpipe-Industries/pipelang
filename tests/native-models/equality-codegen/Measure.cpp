// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <array>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {
using Comparison = std::int64_t(std::int64_t, std::int64_t);

extern "C" Comparison direct asm("Equality.Measure.Comparison.Direct");
extern "C" Comparison constrained asm("Equality.Measure.Comparison.Constrained");

constexpr std::int64_t iterations = 1000000;

std::int64_t elapsedNanoseconds(Comparison& compare) {
    std::int64_t matches = 0;
    const auto start = std::chrono::steady_clock::now();
    for (std::int64_t index = 0; index < iterations; ++index)
        matches += compare(index, index - index % 2);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    if (matches != iterations / 2)
        throw std::runtime_error("comparison disagreed with the expected match count");
    return std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
}
}

int main() {
    std::array<std::int64_t, 9> directTimes;
    std::array<std::int64_t, 9> constrainedTimes;
    for (std::size_t trial = 0; trial < directTimes.size(); ++trial) {
        if (trial % 2 == 0) {
            directTimes[trial] = elapsedNanoseconds(direct);
            constrainedTimes[trial] = elapsedNanoseconds(constrained);
        } else {
            constrainedTimes[trial] = elapsedNanoseconds(constrained);
            directTimes[trial] = elapsedNanoseconds(direct);
        }
    }
    std::sort(directTimes.begin(), directTimes.end());
    std::sort(constrainedTimes.begin(), constrainedTimes.end());
    const auto middle = directTimes.size() / 2;
    std::cout << "Median nanoseconds per " << iterations << " comparisons, direct "
              << directTimes[middle] << ", constrained " << constrainedTimes[middle] << '\n';
}
