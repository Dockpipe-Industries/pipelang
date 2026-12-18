// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NativeNumericExports.hpp"

namespace pipelang::models {
std::string generateInlineIntegerHeader(const Program& program, const std::string& nameSpace,
                                        const NativeNumericExports::Projection& selection);
}
