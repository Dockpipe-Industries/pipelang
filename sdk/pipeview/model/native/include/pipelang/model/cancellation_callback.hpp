// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "callback_failure.hpp"
#include "synchronization.hpp"

#include <functional>
#include <memory>
#include <utility>

namespace pipelang::model {

/// Retain an explicitly transferred host callback. Copies share callback ownership.
/// Invocation does not skip a stopped token: draining and cancellation are source policy.
class CancellationCallback {
public:
    CancellationCallback() = default;

    explicit CancellationCallback(std::function<void(CancellationToken)> callback)
        : callback_(std::make_shared<const std::function<void(CancellationToken)>>(
              std::move(callback)))
    {
        if (!*callback_)
            throw ExecutionFailure("owned cancellation callback is empty");
    }

    void invoke(CancellationToken token) const
    {
        if (!callback_)
            throw ExecutionFailure("owned cancellation callback is empty");
        try {
            (*callback_)(token);
        } catch (...) {
            throw CallbackInvocationFailure(std::current_exception());
        }
    }
    const void* identity() const noexcept { return callback_.get(); }

private:
    std::shared_ptr<const std::function<void(CancellationToken)>> callback_;
};

inline constexpr std::size_t ownedBytes(const CancellationCallback&) noexcept
{
    return sizeof(CancellationCallback);
}

inline constexpr std::size_t ownedElements(const CancellationCallback&) noexcept { return 1; }

inline void validate(const CancellationCallback& value)
{
    if (!value.identity())
        throw ExecutionFailure("owned cancellation callback is empty");
}

}
