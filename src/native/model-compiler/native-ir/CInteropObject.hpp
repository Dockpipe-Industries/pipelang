// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../BorrowedIdentifierAbi.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace pipelang::models::native_ir {

/// Compile the selected entry and stage the object before publishing it.
/// A borrowed reply uses the declared number of caller-owned integer slots.
std::string compileCInteropObject(const std::string& source,
    std::string_view entry,
    std::string_view symbol,
    const std::filesystem::path& cxx,
    const std::filesystem::path& output,
    bool debug,
    const std::vector<std::string>& includes,
    std::string_view operation,
    std::string_view module,
    const std::vector<std::string>& requiredSources,
    bool hostedOwner,
    BorrowedIdentifierAbi borrowed);

}
