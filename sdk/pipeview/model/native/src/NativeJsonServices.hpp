// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "native_app_execution.hpp"

#include <array>

namespace pipelang::native_app_v19 {

// Separate handle space from caller-bound hosted services. The application
// invocation owns these slots, including across synchronous source calls.
class NativeJsonServices final {
public:
    static bool ownsHandle(std::uint64_t handle) noexcept;

    const HostServiceBinding* find(std::uint64_t handle) const noexcept;
    std::uint64_t createReader();
    std::uint64_t createValueOutput(std::uint64_t reader, std::int64_t maximumBytes);
    void release(std::uint64_t handle, bool reader);

private:
    HostServiceBinding* find(std::uint64_t handle) noexcept;
    std::uint64_t retain(std::shared_ptr<HostedService> service);

    std::array<HostServiceBinding, 32> slots_{};
};

}
