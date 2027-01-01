// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <string_view>

namespace pipelang::models {

inline constexpr std::array<std::string_view, 6> serviceNames{
    "filesystem", "process", "network", "host", "native", "synchronization"
};

inline constexpr std::size_t serviceIndex(std::string_view name)
{
    for (std::size_t index = 0; index < serviceNames.size(); ++index) {
        if (serviceNames[index] == name)
            return index;
    }
    return serviceNames.size();
}

using ServiceSelection = std::array<bool, serviceNames.size()>;

}
