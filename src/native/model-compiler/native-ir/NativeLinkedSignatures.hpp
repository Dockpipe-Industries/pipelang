// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../support/support.hpp"

namespace pipelang::models::native_ir {

void verifyNativeLinkedSignatures(const tools::fs::path& executable, const std::set<std::string>& operations);

}
