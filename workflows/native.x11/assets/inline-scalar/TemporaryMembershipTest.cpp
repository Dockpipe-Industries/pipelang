// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryMembership.h"

#include <cassert>
#include <limits>

bool secondUnit(const laboratory::Membership& value);

int main()
{
    using namespace laboratory;
    for (unsigned bit = 0; bit < 64; ++bit) {
        const Membership value(std::uint64_t{1} << bit, 0);
        for (unsigned index = 0; index < 256; ++index)
            assert(value.contains(Channel{index}) == (index == bit));
        assert(!value.contains(Channel{std::numeric_limits<std::uint32_t>::max()}));
    }
    for (unsigned mask = 0; mask < 256; ++mask) {
        const Membership value(0, static_cast<std::uint8_t>(mask));
        for (unsigned index = 0; index < 256; ++index) {
            const auto port = static_cast<Port>(index);
            assert(value.present(port) == (index < 8 && (mask & (1u << index)) != 0));
        }
    }
    assert(secondUnit(Membership(std::uint64_t{1} << 63, 128)));
}
