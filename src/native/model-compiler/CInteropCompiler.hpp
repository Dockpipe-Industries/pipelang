// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "CInteropSyntax.hpp"

namespace pipelang::models {

std::string generateCInterop(const CInteropSource& source, std::string_view entry, std::string_view symbol);

}
