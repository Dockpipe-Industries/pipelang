// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/checked_operation.hpp>

#include <cassert>
#include <vector>

int main()
{
    using namespace pipelang::native::checked;
    constexpr unsigned size = maximumWordInputBytes;
    std::vector<unsigned char> storage(size + 5, 0);
    auto* unaligned = storage.data() + 1;
    unaligned[0] = 13;
    unaligned[size - 1] = 128;
    const auto words = copyWords({unaligned, size}, size);
    assert(words && words[0] == 13 && words[size / 4 - 1] == 0x80000000u);
    unaligned[0] = 0;
    assert(words[0] == 13);
    assert(!copyWords({unaligned, size + 4}, size + 4));
    assert(!copyWords({unaligned, size}, 4));
    assert(!copyWords({unaligned, 3}, 3));
    assert(!copyWords({nullptr, 4}, 4));
    assert(!copyWords({unaligned, 0}, 0));
}
