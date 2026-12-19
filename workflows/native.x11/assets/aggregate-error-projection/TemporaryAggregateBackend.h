// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryAggregatePort.h"

namespace aggregate_projection_proof {
class TemporaryAggregateBackend final : public TemporaryAggregatePort {
public:
    enum class Mode { Success, Failure, Cancelled };
    Mode mode = Mode::Success;
    AggregateError diagnostic{FaultCode::UnexpectedTask, {}, {}, 0, "", false, 0u, 0.0f, {}};
    Callback supplied;
    int calls = 0;

    Status ping(std::stop_token token) override
    {
        ++calls;
        if (token.stop_requested() || mode == Mode::Cancelled)
            return Status::Cancelled("host cancelled");
        if (mode == Mode::Failure)
            return Status::Failure(diagnostic, "host aggregate");
        return Status::Success({});
    }

    Result<std::vector<std::exception_ptr>> faults(std::stop_token) override
    {
        return Result<std::vector<std::exception_ptr>>::Success(diagnostic.taskFaults);
    }

    Result<Callback> callback(std::stop_token) override
    {
        return Result<Callback>::Success(supplied);
    }

    Status accept(Callback callback, std::stop_token token) override
    {
        if (callback)
            callback(token);
        return Status::Success({});
    }
};
}
