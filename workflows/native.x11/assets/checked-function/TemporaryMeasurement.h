// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include <string>

namespace laboratory {
struct Coordinates {
    double vertical = 0;
    double horizontal = 0;
};
struct Configuration {
    const double exponent = 0;
    Coordinates values;
};
struct Output {
    bool valid = false;
    Coordinates values;
};
class Measurement final {
public:
    static bool evaluate(const Configuration& input, double seconds, Output& output, std::string* error);
};
}
