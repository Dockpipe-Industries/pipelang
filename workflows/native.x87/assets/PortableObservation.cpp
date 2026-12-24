// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/floating_environment.hpp>

#include "TemporaryEnvironmentGuard.hpp"
#include "ObservationControls.hpp"
#if defined(__x86_64__) && LDBL_MANT_DIG == 64
#include "TemporaryExtendedObservationCheck.hpp"
#endif

namespace {
namespace observation = pipelang::model::floating_environment;

struct RoundingProfile {
    int mode;
    std::uint32_t portable;
    std::uint32_t binary32;
};


void verifyRounding(RoundingProfile profile)
{
    if (std::fesetround(profile.mode) != 0)
        throw std::runtime_error("cannot select requested rounding mode");

    const auto controls = readControls();
    const auto flags = std::fetestexcept(FE_ALL_EXCEPT);
    const auto observed = pipelang::model::observeFloatingEnvironment();
    const auto required = observation::portableRoundingKnown | observation::binary32RoundingKnown
        | profile.portable | profile.binary32;
    if ((observed & required) != required)
        throw std::runtime_error("observation disagrees with native rounding controls");

#if !defined(__x86_64__) || LDBL_MANT_DIG != 64
    if (pipelang::model::observeExtendedFloatingEnvironment() != 0)
        throw std::runtime_error("unexpected x87 facts on an unsupported target");
#endif
    if (controls != readControls() || std::fegetround() != profile.mode ||
        flags != std::fetestexcept(FE_ALL_EXCEPT))
        throw std::runtime_error("observation modified floating controls or flags");
}
}

int main()
{
    TemporaryEnvironmentGuard restore;
    verifyRounding({FE_TONEAREST, observation::portableNearest, observation::binary32Nearest});
    verifyRounding({FE_DOWNWARD, observation::portableDown, observation::binary32Down});
    verifyRounding({FE_UPWARD, observation::portableUp, observation::binary32Up});
    verifyRounding({FE_TOWARDZERO, observation::portableTowardZero, observation::binary32TowardZero});
#if defined(__x86_64__) && LDBL_MANT_DIG == 64
    verifyExtendedObservation(pipelang::model::observeExtendedFloatingEnvironment);
#endif
}
