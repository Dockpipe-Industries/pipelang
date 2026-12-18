// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "hosted_native_token_scope.hpp"

#include <stop_token>

namespace pipelang::native_app_v19 {

/// Resolve an active native-backed Source token, None, or an already-stopped
/// token. Unknown live Source tokens and distinct native ancestry reject before
/// invoking a callback. Returning the original native token preserves retention
/// and late notification without retaining a Source invocation or scope.
class HostedNativeStopToken final {
public:
    explicit HostedNativeStopToken(const model::CancellationToken& source)
    {
        bool resolved = false;
        bool unknown = false;
        bool distinct = false;
        std::stop_token native;
        for (const auto& state : source.flags_) {
            bool found = false;
            for (const auto& entry : HostedNativeTokenScope::frames()) {
                const auto frame = entry.lock();
                if (frame && frame->owner == std::this_thread::get_id() &&
                    frame->source.flags_.size() == 1 && frame->source.flags_.front() == state) {
                    if (resolved && native != frame->native)
                        distinct = true;
                    if (!resolved)
                        native = frame->native;
                    resolved = true;
                    found = true;
                    break;
                }
            }
            if (!found)
                unknown = true;
        }

        if (!unknown && !distinct) {
            token_ = std::move(native);
            return;
        }
        if (source.is_cancelled()) {
            std::stop_source stopped;
            stopped.request_stop();
            token_ = stopped.get_token();
            return;
        }
        if (unknown)
            throw HostedCallbackProjectionFailure(
                "native callback cancellation requires an active native stop-token projection");
        throw HostedCallbackProjectionFailure(
            "native callback cancellation cannot combine distinct native stop tokens");
    }

    /// The original token retains its native stop state after this scope ends.
    std::stop_token token() const noexcept
    {
        return token_;
    }

private:
    std::stop_token token_;
};

}
