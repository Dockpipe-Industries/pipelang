// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../CheckedProgram.hpp"
#include "../../support/support.hpp"

namespace pipelang::models::native_ir {

// The descriptor supplies only the installed C++ contract. State transitions
// come from the checked owner and its admitted numeric callees.
std::string emitCppOwner(const CheckedProgram& checked, const std::string& entry,
                         const tools::Json& descriptor);

}
