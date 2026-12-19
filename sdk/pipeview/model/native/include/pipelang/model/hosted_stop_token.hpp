// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "cancellation.hpp"

#include <stop_token>

namespace pipelang::native_app_v19 {

/// Bridge native stop requests into Source. Destruction settles the standard
/// stop callback before releasing the unchanged Source cancellation state.
class HostedStopToken final {
private:
    struct Stop {
        model::CancellationSource source;

        void operator()() const noexcept
        {
            source.cancel();
        }
    };

public:
    /// Forward a standard stop request into the unchanged Source cancellation state.
    explicit HostedStopToken(std::stop_token token)
        : callback_(std::move(token), Stop{source_})
    {
    }

    HostedStopToken(const HostedStopToken&) = delete;
    HostedStopToken& operator=(const HostedStopToken&) = delete;

    /// Return the existing Source cancellation value without changing its ABI.
    model::CancellationToken token() const
    {
        return source_.token();
    }

private:
    model::CancellationSource source_;
    std::stop_callback<Stop> callback_;
};

}
