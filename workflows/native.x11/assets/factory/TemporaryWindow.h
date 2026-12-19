// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace measurements {
enum class WindowFault { Invalid, TooLarge, Cancelled };

template<class T>
struct WindowOutcome {
    std::optional<T> value;
    std::optional<WindowFault> error;
    std::string message;
    bool cancelled;

    static WindowOutcome Success(T value)
    {
        return {value, {}, {}, false};
    }
    static WindowOutcome Cancelled(std::string message)
    {
        return {{}, {}, std::move(message), true};
    }
    static WindowOutcome Failure(WindowFault error, std::string message)
    {
        return {{}, error, std::move(message), false};
    }
};

class Window {
public:
    static WindowOutcome<Window> Create(std::int32_t start, std::uint32_t count);
    std::int32_t start() const { return start_; }
    std::uint32_t count() const { return count_; }

private:
    Window(std::int32_t start, std::uint32_t count) : start_(start), count_(count) {}
    std::int32_t start_;
    std::uint32_t count_;
};
}
