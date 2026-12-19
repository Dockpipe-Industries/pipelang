// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryReadingResult.h"

#include <variant>

struct ReadingStatus {
    static ReadingStatus Success(std::monostate)
    {
        return {};
    }

    static ReadingStatus Failure(ReadingIssue issue, std::string message)
    {
        return {issue, std::move(message), false};
    }

    static ReadingStatus Cancelled(std::string message)
    {
        return {{}, std::move(message), true};
    }

    std::optional<ReadingIssue> issue;
    std::string message;
    bool cancelled = false;
};
