// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "hosted_native_stop_token.hpp"
#include "hosted_callback_token.hpp"
#include "native_host.hpp"

#include <exception>
#include <functional>
#include <stop_token>
#include <utility>

namespace pipelang::native_app_v19 {

/// Transfer native callback ownership. Source controls retention and invocation;
/// native cancellation must be representable at the invocation boundary.
inline HostedValue hostedCallback(std::function<void(std::stop_token)> callback)
{
    if (!callback)
        throw HostedCallbackProjectionFailure("owned cancellation callback is empty");
    return HostedValue::fromCallback(model::CancellationCallback(
        [owned = std::move(callback)](model::CancellationToken source) {
            HostedNativeStopToken cancellation(source);
            owned(cancellation.token());
        }));
}

/// Copy callback ownership out of Source. The returned native function keeps its
/// capture alive after the receiver retires and preserves original exceptions.
inline std::function<void(std::stop_token)> hostedNativeCallback(const HostedValue& value)
{
    return [owned = value.callback()](std::stop_token native) {
        HostedCallbackToken cancellation(std::move(native));
        try {
            owned.invoke(cancellation.token());
        } catch (const model::CallbackInvocationFailure& failure) {
            std::rethrow_exception(failure.primary());
        }
    };
}

}
