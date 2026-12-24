// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Deliberate negative controls. This executable is isolated from the SDK.
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string_view>

int main(int argc, char** argv) {
    if (argc != 2)
        return 2;

    const std::string_view mode(argv[1]);
    if (mode == "overflow") {
        volatile int value = std::numeric_limits<int>::max();
        std::printf("%d\n", value + 1);
        return 3;
    }

    if (mode == "bounds") {
        volatile int values[] = {1, 2};
        volatile int index = 2;
        std::printf("%d\n", values[index]);
        return 3;
    }

    if (mode != "address" && mode != "leak" && mode != "clean")
        return 2;

    auto* allocation = static_cast<unsigned char*>(std::malloc(32));
    if (!allocation)
        return 4;
    // Keep the failing offset constant so Clang can instrument the known
    // allocation size on targets without an address sanitizer runtime.
    if (mode == "address") {
        allocation[32] = 42;
        return 3;
    }
    allocation[31] = 42;
    std::printf("%d\n", allocation[31]);
    if (mode != "leak")
        std::free(allocation);
    return 0;
}
