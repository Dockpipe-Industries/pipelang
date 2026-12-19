// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <span>
#include <string>
#include <utility>
#include <variant>

namespace flow {
enum class FaultCode {
    WrongThread,
    ReentrantCall,
    InvalidConfiguration,
    NotInitialized,
    BackendProtocol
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

class Configuration final {
public:
    static Reply<Configuration> create(std::uint32_t rate, bool enabled) {
        if (rate < 1 || rate > 192000)
            return Reply<Configuration>::Failure(FaultCode::InvalidConfiguration, "Stream rate is outside 1..192000");
        return Reply<Configuration>::Success(Configuration(rate, enabled));
    }

    std::uint32_t rate() const noexcept
    {
        return m_rate;
    }
    bool enabled() const noexcept
    {
        return m_enabled;
    }

private:
    Configuration(std::uint32_t rate, bool enabled) : m_rate(rate), m_enabled(enabled) {}
    std::uint32_t m_rate;
    bool m_enabled;
};

struct Observation {
    bool active;
    std::uint32_t accepted;
};

class Port {
public:
    virtual ~Port() = default;
    virtual Reply<Observation> configure(const Configuration &configuration, std::stop_token token) = 0;
    virtual Status setEnabled(bool enabled, std::stop_token token) = 0;
    virtual Reply<std::uint32_t> write(std::span<const float> samples, std::stop_token token) = 0;
    virtual Reply<std::uint32_t> writeBorrowed(std::span<const float> samples, std::stop_token token) = 0;
    virtual Status close() = 0;
};

class Stream final {
public:
    explicit Stream(std::unique_ptr<Port> backend);
    ~Stream();
    Reply<Observation> configure(const Configuration &configuration, std::stop_token token = {});
    Status setEnabled(bool enabled, std::stop_token token = {});
    Reply<std::uint32_t> submit(std::span<const float> samples, std::stop_token token = {});
    Reply<std::uint32_t> submitBorrowed(std::span<const float> samples, std::stop_token token = {});
    Reply<std::uint32_t> submitStale(std::span<const float> samples, std::stop_token token = {});
    Reply<std::uint32_t> submitAltered(std::span<const float> samples, std::stop_token token = {});
    Status close(std::stop_token token = {});

private:
    struct State;
    std::unique_ptr<State> m_state;
};
}
