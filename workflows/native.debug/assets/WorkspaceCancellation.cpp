// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/native_host.hpp>

#include <array>
#include <iostream>

using namespace pipelang::native_app_v19;

extern "C" const HostedModel proof_workspace_cancellation;

int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;

    const auto instance = HostedInstance::bind(proof_workspace_cancellation, {});
    if (!instance.is_success()) {
        std::cerr << instance.error() << '\n';
        return 1;
    }

    pipelang::model::CancellationSource source;
    source.cancel();
    const std::array<HostedCallArgument, 2> arguments{HostedValue::fromText(argv[1]), source.token()};
    pipelang::model::TaskScope scope;
    const auto result = instance.value().startWithValues(scope, arguments).result();
    if (!result.is_success()) {
        std::cerr << result.error() << '\n';
        return 1;
    }
    return result.value().integer() == 42 ? 0 : 1;
}
