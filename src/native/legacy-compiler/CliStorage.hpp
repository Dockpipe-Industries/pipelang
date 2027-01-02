// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../support/support.hpp"

namespace pipelang::cli {
/// Encode a native path for the installed tools' UTF-8 argument protocol.
std::string packagePath(const tools::fs::path& path);

/// Reserve an owner-only staging directory under an existing physical parent.
tools::fs::path privateDirectory(const tools::fs::path& parent, const std::string& prefix);

/// Locate this user's package cache without consulting the working directory.
tools::fs::path defaultCache();
}
