// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../syntax.hpp"
#include "../../support/support.hpp"

namespace pipelang::models::native_ir {

std::string emitCppScope(const Program& program, const std::string& entry, const tools::Json& mapping);
std::string emitCppService(const Program& program, const std::string& entry, const tools::Json& mapping);

}
