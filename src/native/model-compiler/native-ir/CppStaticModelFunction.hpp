// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../syntax.hpp"
#include "../../support/support.hpp"

namespace pipelang::models::native_ir {
std::string emitCppStaticModelFunction(const Program& program, const Declaration& model,
    const tools::Json& mapping);
}
