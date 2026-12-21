// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../support/support.hpp"

namespace pipelang::models::native_ir {

/// Match the linked signatures to the expected native imports before publishing.
void verifyMappedSignatures(const tools::fs::path& executable,
    const tools::fs::path& mapPath,
    const std::set<std::string>& operations,
    bool windows);
void verifySharedRuntimeReference(const tools::fs::path& executable, std::string_view runtimeName);
void verifyNativeLinkedSignatures(const tools::fs::path& executable, const std::set<std::string>& operations);

}
