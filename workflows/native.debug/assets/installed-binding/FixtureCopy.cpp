// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cstdint>

// This local name must never satisfy the provider's external ABI reference.
[[gnu::used]] static const std::uint8_t localMarker
    asm("pipelang_dependency_signature_v1_fixture") = FIXTURE_LOCAL_MARKER;

namespace binding_fixture {

void copyPayload(const std::uint8_t* source, std::uint64_t length, std::uint8_t* destination) noexcept
{
    if (length != 0)
        std::copy_n(source, length, destination);
}

}
