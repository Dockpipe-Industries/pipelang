// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "hosted_native_token_scope.hpp"
#include "hosted_stop_token.hpp"

#include <stop_token>
#include <utility>

namespace pipelang::native_app_v19 {

/// Own the forward cancellation bridge and its opt-in native provenance together.
/// Callers cannot pair a foreign Source token with unrelated native cancellation.
class HostedCallbackToken final {
public:
    explicit HostedCallbackToken(std::stop_token token)
        : source_(token), provenance_(source_.token(), std::move(token))
    {
    }

    HostedCallbackToken(const HostedCallbackToken&) = delete;
    HostedCallbackToken& operator=(const HostedCallbackToken&) = delete;

    /// Return the Source token while its privately paired provenance is active.
    model::CancellationToken token() const
    {
        return source_.token();
    }

private:
    HostedStopToken source_;
    HostedNativeTokenScope provenance_;
};

}
