// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Documentation.hpp"

namespace pipelang::openapi {

inline constexpr std::string_view specificationVersion = "3.1.1";

tools::Json exportDocument(const tools::Json& contract, const tools::Json& model, const Documentation& docs);

}
