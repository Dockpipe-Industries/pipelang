// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cfenv>
#include <stdexcept>

class TemporaryEnvironmentGuard final {
public:
    TemporaryEnvironmentGuard()
    {
        if (std::fegetenv(&saved_) != 0)
            throw std::runtime_error("cannot retain floating environment");
    }

    TemporaryEnvironmentGuard(const TemporaryEnvironmentGuard&) = delete;
    TemporaryEnvironmentGuard& operator=(const TemporaryEnvironmentGuard&) = delete;

    ~TemporaryEnvironmentGuard()
    {
        std::fesetenv(&saved_);
    }

private:
    std::fenv_t saved_;
};
