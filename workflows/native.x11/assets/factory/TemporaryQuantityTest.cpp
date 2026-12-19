// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryQuantity.h"

#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <new>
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
    using measurements::Quantity;
    const auto saved = _mm_getcsr();
    for (unsigned rounding = 0; rounding < 4; ++rounding) {
        for (unsigned denormals = 0; denormals < 4; ++denormals) {
            const unsigned controls = 0x1f80u | (rounding << 13) | ((denormals & 1u) << 6) | ((denormals & 2u) << 14);
            _mm_setcsr(controls);
            allocations = 0;
            countAllocations = true;
            const auto valid = Quantity::Create(7.0f);
            countAllocations = false;
            assert(valid.succeeded() && valid.value().value() == 7.0f && allocations == 0);
            assert((_mm_getcsr() & 0xffc0u) == controls);
            const auto cancelled = Quantity::Create(-2.0f);
            assert(cancelled.cancelled() && cancelled.message().empty());
            const auto invalid = Quantity::Create(0.0f);
            assert(!invalid.succeeded() && !invalid.cancelled()
                && invalid.message() == "quantity requires a finite positive value");
            const auto excessive = Quantity::Create(129.0f);
            assert(!excessive.succeeded() && excessive.message() == "quantity exceeds its admitted range");
            const auto nonfinite = Quantity::Create(std::numeric_limits<float>::quiet_NaN());
            assert(!nonfinite.succeeded() && nonfinite.message() == invalid.message());
            const auto boundary = Quantity::Create(128.0f);
            assert(boundary.succeeded() && std::bit_cast<std::uint32_t>(boundary.value().value())
                == std::bit_cast<std::uint32_t>(128.0f));
            assert((_mm_getcsr() & 0xffc0u) == controls);
        }
    }
    _mm_setcsr(saved);
}
