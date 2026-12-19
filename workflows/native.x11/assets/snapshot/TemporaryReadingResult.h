// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporarySample.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

enum class ReadingIssue { InvalidReport = 8, WrongThread = 12, Offline = 49 };

struct ReadingResult {
    static ReadingResult Success(std::vector<Sample> samples)
    {
        return {std::move(samples), {}, {}, false};
    }

    static ReadingResult Failure(ReadingIssue issue, std::string message)
    {
        return {{}, issue, std::move(message), false};
    }

    static ReadingResult Cancelled(std::string message)
    {
        return {{}, {}, std::move(message), true};
    }

    std::vector<Sample> samples;
    std::optional<ReadingIssue> issue;
    std::string message;
    bool cancelled;
};
