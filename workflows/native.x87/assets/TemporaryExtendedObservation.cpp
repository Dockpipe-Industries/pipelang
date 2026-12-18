// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryExtendedObservationCheck.hpp"
#include "Model.hpp"

#include <iostream>

int main()
{
    try {
        reference::source::NativeProof::ExtendedObservation::Session session;
        verifyExtendedObservation([&] {
            const auto result = session.Observe();
            require(result.is_success(), "extended observation failed its model invocation");
            return result.value();
        });
        std::cout << "PipeLang reference x87 observation passed 112 precision/rounding/mask profiles, "
                     "reserved precision, independent SSE controls and pending status preservation\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
