// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include <optional>
#include <cstdint>
#include <vector>
#include <string>

namespace laboratory {
struct Calibration {
    double gain;
    std::vector<int> unrelated;
};
struct Point {
    double vertical;
    double horizontal;
};
class Meter final {
public:
    explicit Meter(double gain) : calibration_{gain, std::vector<int>(1024, 7)} {}
    std::int64_t widen(std::uint32_t value) const;
    bool accept(double value, std::string& error) const;
    double sample(Point point, double offset) const;
    double measure(const Point& point, double offset) const;
private:
    Calibration calibration_;
};
enum class ReadingMode { Idle, Paused, Live };
enum class Selection { Quiet = 13, Loud = 7 };

class Channel final {
public:
    Channel(ReadingMode mode, int value) : reading_{mode, value} {}
    std::optional<Selection> selection() const noexcept;

private:
    struct Reading {
        ReadingMode mode;
        int value;
    };
    Reading reading_;
};

class Counter final {
public:
    Counter(std::uint32_t value, std::uint32_t mode) : value_(value), mode_(mode) {}
    std::uint32_t count() const noexcept;
private:
    std::uint32_t value_;
    std::uint32_t mode_;
};
}
