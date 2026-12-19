// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Model.hpp"

#include <cassert>
#include <string_view>

int main()
{
    namespace model = pipelang::model;
    model::TaskScope scope;
    model::EvaluationBudget budget;
    model::ObjectOwner owner;
    model::GraphTransaction transaction(owner.domain());
    model::ObjectExecution execution(scope, budget, transaction, {});

    const auto instance = generated_transfer::pl_object_function_0(execution);
    try {
        (void)generated_transfer::pl_object_function_1(execution, instance);
        assert(false);
    } catch (const model::ContextualFailure& fault) {
        assert(std::string_view(fault.what()) == "FaultProof.TransferFault");
        assert(fault.count() == 2 && fault.detail(0) == -7 && fault.detail(1) == 4294967297LL);
        try {
            std::rethrow_exception(fault.primary());
        } catch (const model::ExecutionFailure& original) {
            assert(std::string_view(original.what()) == "transfer interrupted");
            assert(fault.primary() == std::current_exception());
        }
    }
}
