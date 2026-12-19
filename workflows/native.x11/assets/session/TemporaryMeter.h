// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <stdexcept>
#include <utility>
#include <vector>

namespace instrument {
template<class T>
class Reading {
public:
    static Reading Success(T value) { return Reading(value, false, {}); }
    static Reading Cancelled(std::string detail) { return Reading({}, true, std::move(detail)); }
    static Reading Failure(std::string detail) { return Reading({}, false, std::move(detail)); }

    bool succeeded() const { return data_.has_value(); }
    bool cancelled() const { return cancelled_; }
    const std::string& message() const { return detail_; }
    const T& value() const { return data_.value(); }

private:
    Reading(std::optional<T> data, bool cancelled, std::string detail)
        : data_(std::move(data)), cancelled_(cancelled), detail_(std::move(detail)) {}

    std::optional<T> data_;
    bool cancelled_;
    std::string detail_;
};

using Reader = std::function<Reading<float>(float)>;

struct Calibration {
    float origin;
    int* getterCalls = nullptr;
    bool throwOnRead = false;

    float offset() const {
        if (getterCalls)
            ++*getterCalls;
        if (throwOnRead)
            throw std::runtime_error("configuration observed");
        return origin;
    }
};

struct Samples {
    std::vector<float> items;
    const std::vector<float>& values() const noexcept { return items; }
};

class Meter final {
public:
    explicit Meter(Calibration calibration);
    ~Meter();
    Reading<std::optional<float>> measure(const Reader& reader);
    Reading<float> first(const Samples& samples);

private:
    struct State;
    const std::unique_ptr<State> state_;
};
}
