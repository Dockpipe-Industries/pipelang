// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "captured_exception.hpp"

namespace pipelang::model {

/// Make arbitrary host failures eligible for source recovery without losing identity.
class CallbackInvocationFailure final : public ExecutionFailure {
public:
    explicit CallbackInvocationFailure(std::exception_ptr primary)
        : ExecutionFailure(message(primary)), primary_(std::move(primary)) {}

    const std::exception_ptr& primary() const noexcept { return primary_; }

private:
    static std::string message(const std::exception_ptr& primary)
    {
        try {
            if (primary)
                std::rethrow_exception(primary);
        } catch (const std::exception& error) {
            try {
                std::string text(error.what());
                validate(text);
                return text;
            } catch (...) {
                return "host callback failed";
            }
        } catch (...) {
            return "host callback failed";
        }
        return "host callback failed";
    }

    std::exception_ptr primary_;
};


/// Capture the native cause rather than the recovery wrapper used at a host boundary.
inline CapturedException captureException(std::exception_ptr primary)
{
    for (std::size_t depth = 0; depth < 64; ++depth) {
        try {
            if (primary)
                std::rethrow_exception(primary);
        } catch (const CallbackInvocationFailure& callback) {
            primary = callback.primary();
            continue;
        } catch (...) {
            return CapturedException(std::move(primary));
        }
        throw ExecutionFailure("captured exception requires an original exception");
    }
    throw ExecutionFailure("callback exception nesting limit exceeded");
}

}
