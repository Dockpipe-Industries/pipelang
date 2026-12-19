// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <optional>
#include <string>
#include <utility>

namespace measurements {
template<class T>
class Outcome {
public:
    static Outcome Success(T value) {
        return Outcome(std::move(value), false, {});
    }
    static Outcome Cancelled(std::string message) {
        return Outcome({}, true, std::move(message));
    }
    static Outcome Failure(std::string message) {
        return Outcome({}, false, std::move(message));
    }
    bool succeeded() const {
        return value_.has_value();
    }
    bool cancelled() const {
        return cancelled_;
    }
    const std::string& message() const {
        return message_;
    }
    const T& value() const {
        return value_.value();
    }

private:
    Outcome(std::optional<T> value, bool cancelled, std::string message)
        : value_(std::move(value)), cancelled_(cancelled), message_(std::move(message)) {
    }
    std::optional<T> value_;
    bool cancelled_;
    std::string message_;
};

class Quantity final {
public:
    static Outcome<Quantity> Create(float value);
    float value() const noexcept {
        return value_;
    }

private:
    explicit Quantity(float value) : value_(value) {
    }
    float value_;
};
}
