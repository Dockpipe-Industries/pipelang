// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/native_host.hpp>

#include <cassert>
#include <exception>
#include <iostream>
#include <string_view>
#include <thread>

namespace native = pipelang::native_app_v19;
namespace model = pipelang::model;

extern "C" const native::HostedModel transfer_proof;

int main()
{
    model::TaskScope scope;
    const auto binding = native::HostedInstance::bind(transfer_proof, {});
    assert(binding.is_success());
    const auto& instance = binding.value();
    const auto failed = instance.startValue(scope, {});
    while (!failed.completed())
        scope.poll();
    assert(failed.result().is_failure());
    assert(failed.result().error() == "FaultProof.TransferFault");
    std::thread foreign([&] {
        try {
            (void)failed.contextualFailure();
            assert(false);
        } catch (const model::ExecutionFailure& error) {
            assert(std::string_view(error.what()) == "task observed from a different owner thread");
        }
    });
    foreign.join();
    const auto contextual = failed.contextualFailure();
    assert(contextual);
    try {
        std::rethrow_exception(contextual);
    } catch (const model::ContextualFailure& fault) {
        assert(std::string_view(fault.what()) == "FaultProof.TransferFault");
        assert(fault.count() == 2 && fault.detail(0) == -7 && fault.detail(1) == 4294967297LL);
        assert(fault.primary() && fault.primary() != contextual);
        try {
            (void)fault.detail(fault.count());
            assert(false);
        } catch (const std::out_of_range&) {
            // Unused storage slots are not part of the record.
        }
        try {
            std::rethrow_exception(fault.primary());
        } catch (const model::ExecutionFailure& original) {
            assert(std::string_view(original.what()) == "transfer interrupted");
            assert(fault.primary() == std::current_exception());
        }
    }

    const auto expected = instance.startMethod(scope, "Expected", {});
    while (!expected.completed())
        scope.poll();
    assert(expected.result().is_failure() && !expected.contextualFailure());
    const auto cancelled = instance.startMethod(scope, "Cancel", {});
    while (!cancelled.completed())
        scope.poll();
    assert(cancelled.result().is_cancelled() && !cancelled.contextualFailure());
    assert(failed.contextualFailure() == contextual);
    std::cout << "Original exception, signed context and independent ordinary outcomes passed.\n";
}
