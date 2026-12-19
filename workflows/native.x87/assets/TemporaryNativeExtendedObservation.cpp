// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryExtendedObservationCheck.hpp"

#include <pipelang/model/native_host.hpp>

#include <iostream>

namespace native = pipelang::native_app_v19;
extern "C" const native::HostedModel proof_extended_observation;

int main()
{
    try {
        const auto session = native::HostedInstance::bind(proof_extended_observation, {});
        if (!session.is_success())
            throw std::runtime_error(session.error());
        pipelang::model::TaskScope scope;
        verifyExtendedObservation([&] {
            auto task = session.value().startWithValues(scope, {});
            require(task.completed(), "extended observation unexpectedly suspended");
            const auto& result = task.result();
            if (!result.is_success())
                throw std::runtime_error(result.error());
            return result.value().uint32();
        });
        std::cout << "PipeLang native x87 observation passed 112 precision/rounding/mask profiles, "
                     "reserved precision, independent SSE controls and pending status preservation\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
