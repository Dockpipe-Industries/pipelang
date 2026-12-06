// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Status.hpp"
#include <pipelang/model/cancellation.hpp>

#include <chrono>
#include <cstdint>

namespace pipelang::tls {

struct Operation {
    std::chrono::steady_clock::time_point deadline;
    model::CancellationToken cancellation;
    const void* cancellationContext = nullptr;
    std::int32_t (*cancellationProbe)(const void*) = nullptr;

    Status check() const noexcept {
        if (cancellation.is_cancelled() || (cancellationProbe && cancellationProbe(cancellationContext)))
            return Status::Cancelled;
        if (std::chrono::steady_clock::now() >= deadline)
            return Status::TimedOut;
        return Status::Success;
    }
};

}
