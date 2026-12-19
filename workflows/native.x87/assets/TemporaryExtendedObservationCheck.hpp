// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryEnvironmentGuard.hpp"

#include <pipelang/model/floating_environment.hpp>

#include <cfenv>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <xmmintrin.h>

namespace facts = pipelang::model::floating_environment;

namespace {
unsigned short controlWord()
{
    unsigned short value;
    __asm__ volatile("fnstcw %0" : "=m"(value) : : "memory");
    return value;
}

unsigned short statusWord()
{
    unsigned short value;
    __asm__ volatile("fnstsw %0" : "=am"(value) : : "memory");
    return value;
}

void setControl(unsigned short value)
{
    __asm__ volatile("fldcw %0" : : "m"(value) : "memory");
}

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

template<class Invoke>
void verifyExtendedObservation(const Invoke& invoke)
{
    TemporaryEnvironmentGuard restore;
    const auto initialControl = controlWord();
    const auto initialSse = _mm_getcsr();
    constexpr std::uint32_t precisionFacts[] = {
        facts::extendedPrecisionKnown | facts::extendedPrecision24,
        0,
        facts::extendedPrecisionKnown | facts::extendedPrecision53,
        facts::extendedPrecisionKnown | facts::extendedPrecision64
    };
    constexpr std::uint32_t roundingFacts[] = {
        facts::extendedNearest, facts::extendedDown,
        facts::extendedUp, facts::extendedTowardZero
    };
    for (unsigned precision = 0; precision < 4; ++precision) {
        for (unsigned rounding = 0; rounding < 4; ++rounding) {
            for (unsigned unmasked = 0; unmasked < 7; ++unmasked) {
                std::feclearexcept(FE_ALL_EXCEPT);
                auto selected = static_cast<unsigned short>((initialControl & ~0x0f3fU)
                    | (precision << 8) | (rounding << 10) | 0x3fU);
                if (unmasked < 6)
                    selected &= static_cast<unsigned short>(~(1U << unmasked));
                setControl(selected);
                _mm_setcsr((initialSse & ~0x6000U) | (((rounding + 1) % 4) << 13));
                const auto status = statusWord();
                const auto sse = _mm_getcsr();
                const auto observed = invoke();
                const auto expected = precisionFacts[precision] | roundingFacts[rounding]
                    | facts::extendedRoundingKnown | facts::extendedExponentRange80
                    | facts::extendedExceptionMasksKnown
                    | (unmasked == 6 ? facts::extendedAllExceptionsMasked : 0u);
                require(observed == expected, "extended observation disagreed with selected x87 controls");
                require(controlWord() == selected && statusWord() == status && _mm_getcsr() == sse,
                    "extended observation changed controls or status");
            }
        }
    }
    setControl(static_cast<unsigned short>(initialControl | 0x3fU));
    _mm_setcsr(initialSse | 0x1f80U);
    std::feraiseexcept(FE_INVALID | FE_INEXACT);
    const auto status = statusWord();
    const auto sse = _mm_getcsr();
    const auto flags = std::fetestexcept(FE_ALL_EXCEPT);
    require(flags != 0, "status witness did not establish exception flags");
    (void)invoke();
    require(statusWord() == status && _mm_getcsr() == sse
        && std::fetestexcept(FE_ALL_EXCEPT) == flags,
        "extended observation consumed pending exception flags");
}
}
