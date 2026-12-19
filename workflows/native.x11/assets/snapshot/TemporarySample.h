// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <string>
#include <utility>

class Sample {
public:
    enum class Quality { Measured = 42, Missing = 17 };

    struct Data {
        struct Position {
            std::uint16_t index{};
        } position;
        Quality quality{};
    };

    Sample(Data data, std::string label)
        : data(data), label(std::move(label)) {}

    Data data;
    std::string label;
};
