// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "manifest.hpp"
#include <chrono>
#include <system_error>

namespace pipelang::tools {
void packageSdk(const fs::path& prefix, const fs::path& manifest, const std::string& expected, const fs::path& output);
void extractSdk(const fs::path& manifest, const std::string& expected, const fs::path& output);

namespace package_detail {
using RenameDirectory = void(const fs::path&, const fs::path&, std::error_code&);
void extractWithPublisher(const fs::path& manifest, const std::string& expected,
                          const fs::path& output, RenameDirectory& renameDirectory);

// On Windows a transient open handle can deny a directory rename.
// Retry only the publication step, after revalidating on every attempt.
template<class Attempt, class Wait>
std::error_code publishWindowsDirectory(Attempt attempt, Wait wait)
{
    auto delay = std::chrono::milliseconds(25);
    for (int retries = 0; ; ++retries) {
        const auto error = attempt();
        if (retries == 5 || (error != std::errc::permission_denied &&
            error != std::errc::device_or_resource_busy))
            return error;
        wait(delay);
        delay *= 2;
    }
}
}
}
