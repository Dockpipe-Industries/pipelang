// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/native_host.hpp>
#include <pipelang/model/floating_environment.hpp>

#include "ObservationControls.hpp"
#include "TemporaryEnvironmentGuard.hpp"

#include <array>
#include <cfenv>
#include <stdexcept>

using namespace pipelang::native_app_v19;
using namespace pipelang::model;

extern "C" const HostedModel portable_observation;

namespace {
void verify(const HostedInstance& instance, TaskScope& scope, int scenario)
{
    CancellationSource source;
    if (scenario == 2)
        source.cancel();
    std::array<HostedArgument, 2> arguments{static_cast<std::int64_t>(scenario), source.token()};
    const auto controls = readControls();
    const auto flags = std::fetestexcept(FE_ALL_EXCEPT);
    const auto expected = observeFloatingEnvironment();
    const auto outcome = instance.start(scope, arguments).result();
    if (controls != readControls() || flags != std::fetestexcept(FE_ALL_EXCEPT))
        throw std::runtime_error("hosted result changed the calling thread's floating environment");

    if (scenario == 0 && (!outcome.is_success() || static_cast<std::uint32_t>(outcome.value()) != expected))
        throw std::runtime_error("source and SDK rounding observations differ");
    if (scenario == 1 && (!outcome.is_failure() || outcome.error() != "observation refused"))
        throw std::runtime_error("source failure did not reach the host");
    if (scenario == 2 && (!outcome.is_cancelled() || outcome.error() != "observation cancelled"))
        throw std::runtime_error("source cancellation did not reach the host");
}
}

int main()
{
    TemporaryEnvironmentGuard restore;
    const auto session = HostedInstance::bind(portable_observation, {});
    if (!session.is_success())
        throw std::runtime_error(session.error());

    TaskScope scope;
    for (const int mode : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO}) {
        if (std::fesetround(mode) != 0 || std::feclearexcept(FE_ALL_EXCEPT) != 0 ||
            std::feraiseexcept(FE_INEXACT) != 0)
            throw std::runtime_error("could not select the host floating environment");

        for (const int scenario : {0, 1, 2, 0})
            verify(session.value(), scope, scenario);
    }
}
