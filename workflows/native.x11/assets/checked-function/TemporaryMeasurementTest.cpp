// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryMeasurement.h"
#include <cassert>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstddef>
#include <new>
#include <cmath>
#include <limits>
#include <xmmintrin.h>

namespace {
bool countAllocations = false;
std::size_t allocations = 0;
}

void* operator new(std::size_t bytes)
{
    if (countAllocations)
        ++allocations;
    if (void* memory = std::malloc(bytes == 0 ? 1 : bytes))
        return memory;
    throw std::bad_alloc();
}
void* operator new[](std::size_t bytes)
{
    return ::operator new(bytes);
}
void operator delete(void* memory) noexcept
{
    std::free(memory);
}
void operator delete[](void* memory) noexcept
{
    std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept
{
    std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept
{
    std::free(memory);
}

int main()
{
    using namespace laboratory;
    const auto saved = _mm_getcsr();
    for (unsigned rounding = 0; rounding < 4; ++rounding) {
        for (unsigned denormals = 0; denormals < 4; ++denormals) {
            const auto controls = 0x1f80u | (rounding << 13)
                | ((denormals & 1u) << 6) | ((denormals & 2u) << 14);
            _mm_setcsr(controls);
            Configuration configuration{0.0, {4.0, 3.0}};
            Output output{false, {99.0, 88.0}};
            std::string error = "retained";
            allocations = 0;
            countAllocations = true;
            const bool success = Measurement::evaluate(configuration, 3.0, output, &error);
            countAllocations = false;
            assert(success && allocations == 0);
            assert(output.valid && output.values.horizontal == 5.0 && output.values.vertical == 11.0);
            assert(error.empty());
            volatile double horizontal = 4.9;
            volatile double vertical = -7.3;
            volatile double exponent = .25;
            volatile double seconds = 3.6;
            Configuration varying{exponent, {vertical, horizontal}};
            Output nontrivial;
            assert(Measurement::evaluate(varying, seconds, nontrivial, nullptr));
            const double expectedHorizontal = std::hypot(varying.values.horizontal, varying.values.vertical)
                * std::exp(varying.exponent);
            const double power = std::pow(2.0, 3.0) + std::sin(varying.exponent)
                + std::cos(varying.exponent) + std::sqrt(4.0) + std::log10(10.0);
            const double expectedVertical = std::remainder(seconds, 2.0) + power;
            assert(std::bit_cast<std::uint64_t>(nontrivial.values.horizontal)
                == std::bit_cast<std::uint64_t>(expectedHorizontal));
            assert(std::bit_cast<std::uint64_t>(nontrivial.values.vertical)
                == std::bit_cast<std::uint64_t>(expectedVertical));
            assert((_mm_getcsr() & 0xffc0u) == controls);
            assert(!Measurement::evaluate(configuration, -1.0, output, &error));
            assert(error.empty() && output.valid && output.values.horizontal == 5.0 && output.values.vertical == 11.0);
            configuration.values.horizontal = std::numeric_limits<double>::quiet_NaN();
            assert(!Measurement::evaluate(configuration, 0.0, output, &error));
            assert(error == "invalid measurement" && output.values.horizontal == 5.0);
            assert(!Measurement::evaluate(configuration, 0.0, output, nullptr));
        }
    }
    _mm_setcsr(saved);
}
