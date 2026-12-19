// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <cstdint>
#include <thread>

namespace weather {
class Publication;
}

class Sensor {
public:
    bool ready() const { return current.ready; }
    std::uint64_t mask() const { return current.mask; }
    std::uint64_t revision() const { return current.revision; }
    std::uint16_t sample(std::size_t index) const { return samples.at(index); }

private:
    friend class weather::Publication;

    struct State {
        std::uint64_t mask{};
        std::uint64_t revision{};
        std::uint8_t channel{};
        bool ready{};
    };

    const std::thread::id owner = std::this_thread::get_id();
    State current;
    std::array<std::uint16_t, 1024> samples{};
};
