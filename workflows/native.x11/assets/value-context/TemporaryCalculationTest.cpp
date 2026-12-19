// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryCalculation.h"
#include "Model.hpp"

#include <cassert>
#include <string_view>
#include <thread>

int main()
{
    namespace source = value_context::source::ValueContextProof;
    const pipelang::model::CancellationToken token;
    source::Snapshot before;
    source::Calculation typed;
    const auto refused = typed.Begin(before, 2, token);
    assert(refused.is_success() && refused.value().is_failure());
    assert(refused.value().error().code == source::FaultCode::Invalid);
    assert(typed.Begin(before, 4, token).value().is_success());
    assert(typed.Step(token).value().is_success());
    const auto cancelled = typed.Step(token);
    assert(cancelled.is_success() && cancelled.value().is_cancelled());
    assert(cancelled.value().error().code == source::FaultCode::Cancelled);
    assert(cancelled.value().error().message == "Step cancelled");

    TemporaryCalculation calculation;
    int accepted = -1;
    assert(calculation.Calculate(1, token, &accepted));
    assert(calculation.total() == 4 && accepted == 4);

    struct Refusal {
        int mode;
        std::string_view message;
    };
    const Refusal refusals[] = {
        {2, "Begin refused"},
        {3, "Step refused"},
        {4, "Step cancelled"},
        {5, "Finish refused"},
        {6, "Finish cancelled"},
        {7, "evaluation"},
        {8, "integer"},
        {9, "integer"},
        {10, "calculation context turn limit exceeded"}
    };
    for (const auto& refusal : refusals) {
        accepted = -1;
        assert(!calculation.Calculate(refusal.mode, token, &accepted));
        assert(calculation.total() == 4 && accepted == 0);
        assert(calculation.error().find(refusal.message) != std::string::npos);
    }

    pipelang::model::CancellationSource cancellation;
    cancellation.cancel();
    accepted = -1;
    assert(!calculation.Calculate(1, cancellation.token(), &accepted));
    assert(calculation.error() == "Begin cancelled");
    assert(calculation.total() == 4 && accepted == 0);

    // Whole calls can move sequentially between threads; private progress from
    // every rejected call must have been destroyed before the next Begin.
    std::thread next([&] {
        assert(calculation.Calculate(1, token, &accepted));
    });
    next.join();
    assert(calculation.total() == 8 && accepted == 4);
    assert(calculation.error().empty());
    assert(calculation.Calculate(1, token, nullptr));
    assert(calculation.total() == 12);
}
