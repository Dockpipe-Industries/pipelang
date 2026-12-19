// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

namespace laboratory {
enum class Channel : std::uint32_t {};
enum class Port : std::uint8_t {};

class Membership final {
public:
    Membership(std::uint64_t bits, std::uint8_t ports) : bits_(bits), ports_(ports) {}

    bool contains(Channel channel) const noexcept;
    bool present(Port port) const noexcept;

private:
    std::uint64_t bits_;
    std::uint8_t ports_;
};
}

#include "Membership.hpp"
#include "Present.hpp"
