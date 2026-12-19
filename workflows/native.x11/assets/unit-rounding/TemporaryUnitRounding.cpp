// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/native_host.hpp>

#include <cassert>
#include <cfenv>

namespace native = pipelang::native_app_v19;
extern "C" const native::HostedModel proof_unit_rounding;

int main()
{
    const auto previous = std::fegetround();
    assert(previous != -1 && std::fesetround(FE_TONEAREST) == 0);
    auto binding = native::HostedInstance::bind(proof_unit_rounding, {});
    assert(binding.is_success());
    pipelang::model::TaskScope tasks;
    const auto invoke = [&] { return binding.value().startValue(tasks, {}).result(); };
    const auto first = invoke();
    assert(first.is_success() && first.value().integer() == 0);

    assert(std::fesetround(FE_DOWNWARD) == 0);
    const auto rounded = invoke();
    const auto constructed = native::HostedInstance::bind(proof_unit_rounding, {});
    assert(std::fegetround() == FE_DOWNWARD);
    assert(std::fesetround(previous) == 0);
    constexpr auto expected = "float32 requires round-to-nearest floating mode";
    assert(rounded.is_failure() && rounded.error() == expected);
    assert(constructed.is_failure() && constructed.error() == expected);
}
