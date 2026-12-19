// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryScalar.h"
#include <cassert>
#include <cstdlib>
#include <cstddef>
#include <new>
#include <exception>
#include <limits>
#include <string_view>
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

int main(int argc, char** argv)
{
    using namespace laboratory;
    if (argc == 2) {
        const auto mode = static_cast<std::uint32_t>(std::string_view(argv[1]).front() - '0');
        std::set_terminate([] { std::_Exit(86); });
        if (mode == 5)
            (void)Channel(ReadingMode::Live, 1).selection();
        else
            (void)Counter(7, mode).count();
        return 0;
    }
    const Meter meter(2.0);
    std::string error = "stale";
    assert(meter.accept(10.0, error) && error.empty());
    assert(!meter.accept(-1.0, error) && error == "Outside measurement range");
    assert(meter.accept(0.0, error) && error.empty());
    assert(meter.widen(0) == 1);
    assert(meter.widen(std::numeric_limits<std::uint32_t>::max()) == 4294967296LL);
    const auto saved = _mm_getcsr();
    for (unsigned rounding = 0; rounding < 4; ++rounding) {
        for (unsigned denormals = 0; denormals < 4; ++denormals) {
            const auto controls = 0x1f80u | (rounding << 13)
                | ((denormals & 1u) << 6) | ((denormals & 2u) << 14);
            _mm_setcsr(controls);
            allocations = 0;
            countAllocations = true;
            assert(!Channel(ReadingMode::Idle, -1).selection());
            assert(Channel(ReadingMode::Live, -1).selection() == Selection::Quiet);
            assert(Channel(ReadingMode::Live, 0).selection() == Selection::Loud);
            const auto value = meter.measure({4.0, 3.0}, 1.0);
            const auto sample = meter.sample({4.0, 3.0}, 1.0);
            assert(sample == value);
            const auto zero = Counter(0, 0).count();
            const auto maximum = Counter(std::numeric_limits<std::uint32_t>::max(), 0).count();
            countAllocations = false;
            assert(value == 11.0 && zero == 0 && maximum == std::numeric_limits<std::uint32_t>::max());
            assert(allocations == 0 && (_mm_getcsr() & 0xffc0u) == controls);
        }
    }
    _mm_setcsr(saved);
}
