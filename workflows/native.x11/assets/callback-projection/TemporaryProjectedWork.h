// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryEnvelope.h"
#include "TemporaryProbePort.h"
#include <memory>

namespace callback_projection_proof {
class TemporaryProjectedWork {
public:
    explicit TemporaryProjectedWork(std::unique_ptr<TemporaryProbePort> port);
    ~TemporaryProjectedWork();
    Status ping(std::stop_token cancellation);
    Status retain(Callback callback, std::stop_token cancellation);
    Status invoke(std::stop_token cancellation);
    Result<std::vector<std::exception_ptr>> errors(std::stop_token cancellation);
    Result<Callback> echoCallback(Callback callback, std::stop_token cancellation);
    Result<std::exception_ptr> echoError(std::exception_ptr primary, std::stop_token cancellation);
    Result<std::vector<std::exception_ptr>> echoErrors(std::vector<std::exception_ptr> faults,
        std::stop_token cancellation);
    Result<std::vector<std::exception_ptr>> echoErrorArray(std::vector<std::exception_ptr> faults,
        std::stop_token cancellation);
    Result<std::vector<Callback>> echoCallbacks(std::vector<Callback> callbacks, std::stop_token cancellation);
    Result<TemporaryEnvelope> echoEnvelope(TemporaryEnvelope envelope, std::stop_token cancellation);
    Status clear(std::stop_token cancellation);

private:
    struct State;
    std::unique_ptr<State> m_state;
};
}
