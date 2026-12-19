// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <exception>
#include <functional>
#include <future>
#include <optional>
#include <stop_token>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace queueproof {

enum class FaultCode { Invalid, Scheduler, Cancelled };
struct Fault {
    FaultCode code;
    int nativeCode;
    std::optional<int> cleanup;
    bool stopped;
};

template<class T>
class Reply {
public:
    static Reply Success(T value)
    {
        Reply result;
        result.m_value.emplace(std::move(value));
        return result;
    }

    static Reply Failure(Fault error, std::string message)
    {
        Reply result;
        result.m_error = error;
        result.m_message = std::move(message);
        return result;
    }

    static Reply Cancelled(std::string message)
    {
        Reply result;
        result.m_cancelled = true;
        result.m_message = std::move(message);
        return result;
    }

    bool succeeded() const { return m_value.has_value(); }
    bool cancelled() const { return m_cancelled; }
    const std::optional<Fault>& error() const { return m_error; }
    const std::string& message() const { return m_message; }
    T& value() { return *m_value; }
    const T& value() const { return *m_value; }

private:
    std::optional<T> m_value;
    std::optional<Fault> m_error;
    std::string m_message;
    bool m_cancelled = false;
};

using Status = Reply<std::monostate>;

enum class QueueCode { Full = 23, Closed = 29 };
class QueueResult {
public:
    static QueueResult Success()
    {
        return QueueResult(true, false, {}, {});
    }
    static QueueResult Failure(QueueCode code, std::string message)
    {
        return QueueResult(false, false, code, std::move(message));
    }
    static QueueResult Cancelled(std::string message)
    {
        return QueueResult(false, true, {}, std::move(message));
    }
    bool succeeded() const { return m_success; }
    bool cancelled() const { return m_cancelled; }
    const std::optional<QueueCode>& error() const { return m_error; }
    const std::string& message() const { return m_message; }

private:
    QueueResult(bool success, bool cancelled, std::optional<QueueCode> error, std::string message)
        : m_success(success), m_cancelled(cancelled), m_error(error), m_message(std::move(message)) {}
    bool m_success;
    bool m_cancelled;
    std::optional<QueueCode> m_error;
    std::string m_message;
};

class Executor {
public:
    virtual ~Executor() = default;
    virtual QueueResult enqueue(std::function<void(std::stop_token)> callback, std::stop_token token) = 0;
};

class TransferFault final : public std::exception {
public:
    TransferFault(std::exception_ptr original, std::int64_t close, std::int64_t remove)
        : primary(std::move(original)), close(close), remove(remove) {}
    const char* what() const noexcept override { return "queued transfer fault"; }
    std::exception_ptr primary;
    std::int64_t close;
    std::int64_t remove;
};

class Transfer {
public:
    static Reply<std::future<Reply<std::int64_t>>> submit(Executor& executor,
        std::string label, std::vector<std::uint8_t> data, std::stop_token cancellation = {});
};

}
