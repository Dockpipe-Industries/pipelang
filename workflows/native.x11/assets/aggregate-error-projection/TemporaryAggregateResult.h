// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryAggregateError.h"
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace aggregate_projection_proof {

template<class T>
class Result final {
public:
    static Result Success(T value)
    {
        return Result(Outcome::Success, std::move(value), std::nullopt, {});
    }

    static Result Cancelled(std::string message)
    {
        return Result(Outcome::Cancelled, std::nullopt, std::nullopt, std::move(message));
    }

    static Result Failure(AggregateError error, std::string message)
    {
        return Result(Outcome::Failure, std::nullopt, std::move(error), std::move(message));
    }

    const T &value() const
    {
        if (!succeeded() || !m_value)
            throw std::logic_error("Result value requires Success");
        return *m_value;
    }

    const std::optional<AggregateError> &error() const noexcept
    {
        return m_error;
    }

    const std::string &message() const noexcept
    {
        return m_message;
    }

    bool succeeded() const noexcept
    {
        return m_outcome == Outcome::Success;
    }

    bool cancelled() const noexcept
    {
        return m_outcome == Outcome::Cancelled;
    }

private:
    enum class Outcome { Success, Cancelled, Failure };

    Result(Outcome outcome, std::optional<T> value, std::optional<AggregateError> error, std::string message)
        : m_outcome(outcome), m_value(std::move(value)), m_error(error), m_message(std::move(message))
    {
    }

    Outcome m_outcome;
    std::optional<T> m_value;
    std::optional<AggregateError> m_error;
    std::string m_message;
};

}
