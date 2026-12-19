// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BorrowedIdentifierAbi.hpp"
#include "CInteropSyntax.hpp"

#include <set>

namespace pipelang::models {

/// Emit a checked operation or direct ABI entry. Reject incompatible
/// borrowed reply shapes before the native compiler receives the source.
std::string generateCInterop(const CInteropSource& source,
    std::string_view entry,
    std::string_view symbol,
    std::string_view operation,
    std::string_view module,
    const std::set<std::string>& requiredSymbols,
    bool hostedOwner,
    BorrowedIdentifierAbi borrowed);

}
