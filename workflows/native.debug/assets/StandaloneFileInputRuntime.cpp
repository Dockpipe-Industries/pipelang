// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeFileInput.hpp"

#include <filesystem>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

std::size_t descriptorCount()
{
    return static_cast<std::size_t>(
        std::distance(std::filesystem::directory_iterator("/proc/self/fd"), std::filesystem::directory_iterator{}));
}

}

int main(int argc, char** argv)
{
    using namespace pipelang;
    try {
        require(argc == 4, "expected empty file, nonempty file, and a missing path");

        model::CancellationSource cancellation;
        cancellation.cancel();
        const auto cancelled = native_app_v19::readFileBytes(argv[3], 4, cancellation.token());
        require(cancelled.is_cancelled() && cancelled.error() == "file.cancelled", "expected pre-cancellation");

        const auto initialDescriptors = descriptorCount();
        for (int attempt = 0; attempt < 16; ++attempt) {
            const auto oversized = native_app_v19::readFileBytes(argv[2], 3, {});
            require(oversized.is_failure() && oversized.error() == "file.input_limit", "expected size limit failure");
            const auto missing = native_app_v19::readFileBytes(argv[3], 4, {});
            require(missing.is_failure() && missing.error() == "file.open_failed", "expected open failure");
        }
        require(descriptorCount() == initialDescriptors, "failed reads leaked file descriptors");

        const auto empty = native_app_v19::readFileBytes(argv[1], 0, {});
        require(empty.is_success() && empty.value().length() == 0, "expected an empty value at the zero-byte limit");
        const auto negative = native_app_v19::readFileBytes(argv[2], -1, {});
        require(negative.is_failure() && negative.error() == "file.invalid_limit", "expected invalid limit failure");
        const auto tooLarge = native_app_v19::readFileBytes(argv[2], model::maximumByteBufferBytes + 1, {});
        require(tooLarge.is_failure() && tooLarge.error() == "file.invalid_limit", "expected SDK ceiling failure");
        require(descriptorCount() == initialDescriptors, "successful reads leaked file descriptors");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
