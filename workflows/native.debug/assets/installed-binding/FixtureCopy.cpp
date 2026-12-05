// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cstdint>

namespace binding_fixture {

void copyPayload(const std::uint8_t* source, std::uint64_t length, std::uint8_t* destination) noexcept
{
    if (length != 0)
        std::copy_n(source, length, destination);
}

}
