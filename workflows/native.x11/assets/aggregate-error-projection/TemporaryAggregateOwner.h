// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryAggregatePort.h"
#include <memory>

namespace aggregate_projection_proof {
class TemporaryAggregateOwner {
public:
    explicit TemporaryAggregateOwner(std::unique_ptr<TemporaryAggregatePort> port);
    ~TemporaryAggregateOwner();
    Status ping(std::stop_token cancellation);
    Status fail(std::vector<std::exception_ptr> faults, std::stop_token cancellation);
    Result<std::vector<std::exception_ptr>> faults(std::stop_token cancellation);
    Result<Callback> callback(std::stop_token cancellation);
    Status accept(Callback callback, std::stop_token cancellation);
    Status invokeReturned(std::stop_token cancellation);
    Status cancel(std::stop_token cancellation);
    Status badCancel(std::vector<std::exception_ptr> faults, std::stop_token cancellation);
    Status negativeZeroCancel(std::stop_token cancellation);

private:
    struct State;
    std::unique_ptr<State> m_state;
};
}
