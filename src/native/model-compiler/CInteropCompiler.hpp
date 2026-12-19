// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "CInteropSyntax.hpp"

#include <set>

namespace pipelang::models {

std::string generateCInterop(const CInteropSource& source,
    std::string_view entry,
    std::string_view symbol,
    std::string_view operation, std::string_view module,
    const std::set<std::string>& requiredSymbols, bool hostedOwner);

}
