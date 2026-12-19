// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace meter {

class Status {
public:
    static Status Success()
    {
        return Status(true, {});
    }
    static Status Cancelled(std::string message)
    {
        Status result(false, std::move(message));
        result.cancelled_ = true;
        return result;
    }

    bool cancelled() const noexcept
    {
        return cancelled_;
    }

    static Status Failure(std::string message)
    {
        return Status(false, std::move(message));
    }

    bool succeeded() const noexcept
    {
        return succeeded_;
    }
    const std::string& error() const noexcept
    {
        return error_;
    }

private:
    Status(bool succeeded, std::string error)
        : succeeded_(succeeded), error_(std::move(error))
    {
    }

    bool succeeded_;
    bool cancelled_ = false;
    std::string error_;
};

template<class T>
class Reply {
public:
    static Reply Success(T value)
    {
        return Reply(true, std::move(value), {});
    }
    static Reply Cancelled(std::string message)
    {
        Reply result(false, {}, std::move(message));
        result.cancelled_ = true;
        return result;
    }

    bool cancelled() const noexcept
    {
        return cancelled_;
    }

    static Reply Failure(std::string message)
    {
        return Reply(false, {}, std::move(message));
    }

    bool succeeded() const noexcept
    {
        return succeeded_;
    }
    const T& value() const noexcept
    {
        return value_;
    }
    const std::string& error() const noexcept
    {
        return error_;
    }

private:
    Reply(bool succeeded, T value, std::string error)
        : succeeded_(succeeded), value_(std::move(value)), error_(std::move(error))
    {
    }

    bool succeeded_;
    bool cancelled_ = false;
    T value_;
    std::string error_;
};

struct Reading {
    std::uint64_t revision;
    bool active;
};

class Gauge {
public:
    Gauge();
    Reply<std::optional<std::uint64_t>> revision(bool present);
    Status clear();
    Reply<std::optional<std::uint64_t>> clearRevision();
    Status set(bool enabled);
    Reply<bool> exchange(bool enabled, bool cancelled, bool available);
    Status update(bool enabled, bool cancelled, bool available);
    Reply<Reading> snapshot() const;

private:
    const std::thread::id owner;
    Reading reading;
};

}
