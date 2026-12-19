// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryCalibration.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace meter {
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

class Limit final {
public:
    explicit Limit(int value) : m_value(value) {}

    int value() const noexcept
    {
        return m_value;
    }

private:
    int m_value;
};

class Reading final {
public:
    Reading(int id,
        std::string label,
        Calibration calibration,
        std::vector<std::int32_t> samples,
        std::vector<Calibration> history)
        : calibration(calibration), samples(std::move(samples)), history(std::move(history)),
          m_id(id), m_label(std::move(label)) {}

    Calibration calibration;
    std::vector<std::int32_t> samples;
    std::vector<Calibration> history;

    int id() const noexcept
    {
        return m_id;
    }

    const std::string &label() const noexcept
    {
        return m_label;
    }

private:
    int m_id;
    std::string m_label;
};

class Port {
public:
    virtual ~Port() = default;
    virtual Status initialize(std::stop_token cancellation = {}) = 0;
    virtual Reply<Reading> read(std::int32_t id, std::stop_token cancellation = {}) = 0;
    virtual Status shutdown() = 0;
};

class Session final {
public:
    Session(Limit options, std::unique_ptr<Port> backend);
    ~Session();
    Status initialize(std::stop_token cancellation = {});
    Reply<Reading> read(std::int32_t id, std::stop_token cancellation = {});
    Status shutdown(std::stop_token cancellation = {});

private:
    struct State;
    std::unique_ptr<State> m_state;
};
}
