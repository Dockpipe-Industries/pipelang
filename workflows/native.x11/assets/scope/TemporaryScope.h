// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <utility>
#include <variant>

namespace meter {
enum class FaultCode {
    WrongThread,
    ReentrantCall,
    Busy
};

template<class T>
class Reply final {
public:
    static Reply Success(T value)
    {
        return Reply(Outcome::Success, std::move(value), std::nullopt, {});
    }

    static Reply Cancelled(std::string message)
    {
        return Reply(Outcome::Cancelled, std::nullopt, std::nullopt, std::move(message));
    }

    static Reply Failure(FaultCode code, std::string message)
    {
        return Reply(Outcome::Failure, std::nullopt, code, std::move(message));
    }

    const T &value() const
    {
        if (!succeeded() || !m_value)
            throw std::logic_error("Reply value requires Success");
        return *m_value;
    }

    const std::optional<FaultCode> &error() const noexcept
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

    Reply(Outcome outcome, std::optional<T> value, std::optional<FaultCode> error, std::string message)
        : m_outcome(outcome), m_value(std::move(value)), m_error(error), m_message(std::move(message))
    {
    }

    Outcome m_outcome;
    std::optional<T> m_value;
    std::optional<FaultCode> m_error;
    std::string m_message;
};

using Status = Reply<std::monostate>;

namespace detail { class ScopeState; }

class FirstScope final {
public:
    static Reply<std::unique_ptr<FirstScope>> createExclusive(std::stop_token cancellation = {});
    ~FirstScope();
    FirstScope(const FirstScope&) = delete;
    FirstScope& operator=(const FirstScope&) = delete;

    Status finish(std::stop_token cancellation = {});

private:
    explicit FirstScope(std::unique_ptr<detail::ScopeState> state);
    std::unique_ptr<detail::ScopeState> m_state;
};

class SecondScope final {
public:
    static Reply<std::unique_ptr<SecondScope>> ownCurrent(std::stop_token cancellation = {});
    ~SecondScope();
    SecondScope(const SecondScope&) = delete;
    SecondScope& operator=(const SecondScope&) = delete;

    Status finish(std::stop_token cancellation = {});

private:
    explicit SecondScope(std::unique_ptr<detail::ScopeState> state);
    std::unique_ptr<detail::ScopeState> m_state;
};

}
