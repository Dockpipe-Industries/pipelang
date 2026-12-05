// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "support.hpp"

namespace pipelang::openapi {

void addExamples(tools::Json& operation, const tools::Json& schemas, const std::string& authored,
                 const std::string& location);

}
