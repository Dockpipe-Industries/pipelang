// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/native_host.hpp>

#include <array>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>

using namespace std::chrono_literals;
using namespace pipelang::native_app_v19;
using pipelang::model::CancellationSource;
using pipelang::model::TaskScope;

extern "C" const HostedModel proof_process_cancellation;

int main(int argc, char* argv[])
{
    if (argc != 3)
        return 2;

    const auto model = HostedInstance::bind(proof_process_cancellation, {});
    if (!model.is_success()) {
        std::cerr << model.error() << '\n';
        return 1;
    }

    CancellationSource source;
    const std::array<HostedCallArgument, 3> arguments{
        HostedValue::fromText(argv[1]), HostedValue::fromText(argv[2]), source.token()
    };
    const auto marker = std::filesystem::path(argv[2]) / "writing";
    bool observedOutput = false;
    std::jthread canceller([&] {
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!std::filesystem::exists(marker) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(5ms);
        observedOutput = std::filesystem::exists(marker);
        source.cancel();
    });

    TaskScope scope;
    const auto result = model.value().startWithValues(scope, arguments).result();
    canceller.join();
    if (!result.is_success()) {
        std::cerr << result.error() << '\n';
        return 1;
    }
    if (!observedOutput || result.value().integer() != 42) {
        std::cerr << "the PipeLang invocation did not observe live tool cancellation\n";
        return 1;
    }
    return 0;
}
