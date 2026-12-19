// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "result.hpp"

#include <exception>
#include <string>
#include <utility>

namespace pipelang::model {

/// Own the original native exception independently of its lexical recovery scope.
/// The opaque native payload stays host-owned; text is materialized only on request.
class CapturedException {
public:
    CapturedException() = default;

    explicit CapturedException(std::exception_ptr primary) : primary_(std::move(primary))
    {
        if (!primary_)
            throw ExecutionFailure("captured exception requires an original exception");
    }

    const std::exception_ptr& primary() const noexcept { return primary_; }

    std::string message() const
    {
        if (!primary_)
            throw ExecutionFailure("captured exception value is empty");
        try {
            std::rethrow_exception(primary_);
        } catch (const std::exception& error) {
            return safeErrorMessage(error);
        } catch (...) {
            return "host callback failed";
        }
    }

private:
    std::exception_ptr primary_;
};

inline constexpr std::size_t ownedBytes(const CapturedException&) noexcept
{
    return sizeof(CapturedException);
}

inline constexpr std::size_t ownedElements(const CapturedException&) noexcept { return 1; }

inline void validate(const CapturedException& value)
{
    if (!value.primary())
        throw ExecutionFailure("captured exception value is empty");
}

}
