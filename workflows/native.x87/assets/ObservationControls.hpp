// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#if defined(__x86_64__)
#include <xmmintrin.h>
#endif

inline std::uint64_t readControls()
{
#if defined(__aarch64__)
    std::uint64_t controls;
    asm volatile("mrs %0, fpcr" : "=r"(controls) : : "memory");
    return controls;
#elif defined(__x86_64__)
    unsigned short controls;
    asm volatile("fnstcw %0" : "=m"(controls) : : "memory");
    return (std::uint64_t{controls} << 32) | _mm_getcsr();
#elif defined(__riscv) && __riscv_xlen == 64
    std::uint64_t controls;
    asm volatile("frcsr %0" : "=r"(controls) : : "memory");
    return controls;
#else
#error Unsupported observation architecture
#endif
}
