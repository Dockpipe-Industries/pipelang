// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <memory>
#include <stdexcept>

class TemporaryRetainedCause final : public std::runtime_error {
public:
    explicit TemporaryRetainedCause(std::shared_ptr<int> retained)
        : std::runtime_error("retained native cause"), retained_(std::move(retained))
    {
    }

private:
    std::shared_ptr<int> retained_;
};
