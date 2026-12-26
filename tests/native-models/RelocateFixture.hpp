// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <chrono>
#include <filesystem>
#include <system_error>
#include <thread>

namespace pipelang::tests {

inline void relocateFixture(const std::filesystem::path& source,
                            const std::filesystem::path& destination) {
#ifdef _WIN32
    // A scanner can hold a newly installed file open without delete sharing.
    // Retry the same rename only. Never copy around a lock or remove a target.
    constexpr auto delay = std::chrono::milliseconds(50);
    for (int attempt = 0; attempt < 20; ++attempt) {
        std::error_code error;
        std::filesystem::rename(source, destination, error);
        if (!error)
            return;
        if (error != std::errc::permission_denied && error != std::errc::device_or_resource_busy)
            throw std::filesystem::filesystem_error("relocate fixture", source, destination, error);
        std::this_thread::sleep_for(delay);
    }
#endif
    std::filesystem::rename(source, destination);
}

}
