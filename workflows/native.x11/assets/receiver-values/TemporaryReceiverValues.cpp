// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/native_host.hpp>

#include <cassert>
#include <iostream>

namespace native = pipelang::native_app_v19;
extern "C" const native::HostedModel proof_receiver_values;

int main()
{
    auto binding = native::HostedInstance::bind(proof_receiver_values, {});
    assert(binding.is_success());
    pipelang::model::TaskScope tasks;
    auto& instance = binding.value();
    for (int batch = 1; batch <= 16; ++batch) {
        const auto result = instance.startValue(tasks, {}).result();
        if (result.is_failure()) {
            std::cerr << result.error() << '\n';
            return 1;
        }
        assert(result.is_success() && result.value().integer() == batch * 256);
    }

    for (int batch = 1; batch <= 4; ++batch) {
        const auto result = instance.startMethod(tasks, "Sequences", {}).result();
        if (result.is_failure()) {
            std::cerr << result.error() << '\n';
            return 2;
        }
        assert(result.is_success() && result.value().integer() == batch * 1024);
    }

    const auto final = instance.startMethod(tasks, "Check", {}).result();
    assert(final.is_success() && final.value().integer() == 0);
    const auto persisted = instance.startMethod(tasks, "CheckBranch", {}).result();
    assert(persisted.is_success() && persisted.value().integer() == 0);
}
