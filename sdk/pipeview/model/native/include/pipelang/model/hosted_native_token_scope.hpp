// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "cancellation.hpp"
#include "hosted_callback_projection_failure.hpp"

#include <algorithm>
#include <memory>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

namespace pipelang::native_app_v19 {

/// Explicitly opt an invocation into native callback token projection. Weak
/// owner-thread frames retire with this scope, including non-LIFO retirement.
/// A resolved standard token owns its native state and never borrows this frame.
inline constexpr std::size_t maximumHostedCallbackScopes = 64;

class HostedNativeTokenScope final {
private:
    struct Frame {
        model::CancellationToken source;
        std::stop_token native;
        std::thread::id owner = std::this_thread::get_id();
    };

    static auto& frames()
    {
        static thread_local std::vector<std::weak_ptr<Frame>> active;
        std::erase_if(active, [](const auto& frame) { return frame.expired(); });
        return active;
    }

    friend class HostedNativeStopToken;
    friend class HostedCallbackToken;

    /// The Source token must be the value just constructed from this native
    /// token by HostedStopToken. Generated projections own both scopes together.
    HostedNativeTokenScope(model::CancellationToken source,
        std::stop_token native)
    {
        auto& active = frames();
        if (active.size() >= maximumHostedCallbackScopes)
            throw HostedCallbackProjectionFailure("native callback projection scope limit exceeded");
        frame_ = std::make_shared<Frame>(Frame{std::move(source), std::move(native)});
        active.push_back(frame_);
    }

public:
    HostedNativeTokenScope(const HostedNativeTokenScope&) = delete;
    HostedNativeTokenScope& operator=(const HostedNativeTokenScope&) = delete;

private:
    std::shared_ptr<Frame> frame_;
};

}
