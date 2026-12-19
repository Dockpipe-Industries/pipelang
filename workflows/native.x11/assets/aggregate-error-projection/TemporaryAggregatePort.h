// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryAggregateResult.h"
#include <functional>
#include <stop_token>
#include <variant>

namespace aggregate_projection_proof {
using Status = Result<std::monostate>;
using Callback = std::function<void(std::stop_token)>;

class TemporaryAggregatePort {
public:
    virtual ~TemporaryAggregatePort() = default;
    virtual Status ping(std::stop_token token) = 0;
    virtual Result<std::vector<std::exception_ptr>> faults(std::stop_token token) = 0;
    virtual Result<Callback> callback(std::stop_token token) = 0;
    virtual Status accept(Callback callback, std::stop_token token) = 0;
};
}
