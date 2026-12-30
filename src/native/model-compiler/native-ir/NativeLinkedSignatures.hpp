// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../support/support.hpp"
#include "Target.hpp"

namespace pipelang::models::native_ir {

void verifyProviderSymbols(ObjectFormat format, std::string_view member, std::string_view archive);
void verifyNumericPackageImports(const Target& target, std::string_view object, std::string_view entry);

std::set<std::string> verifyPackageImports(ObjectFormat format, std::string_view object, std::string_view llvmIr,
                                           const std::set<std::string>& operations, std::string_view target,
                                           std::string_view hostSymbol);
void verifyLinkedRuntimeImports(const tools::fs::path& executable, const std::set<std::string>& imports,
                                const tools::fs::path& sharedRuntime = {});

/// Match the linked signatures to the expected native imports before publishing.
void verifyMappedSignatures(const tools::fs::path& executable,
    const tools::fs::path& mapPath,
    const std::set<std::string>& operations,
    bool windows, const std::set<std::string>& runtimeImports);
void verifySharedRuntimeReference(const tools::fs::path& executable, std::string_view runtimeName);
void verifyNativeLinkedSignatures(std::string_view receiver, const tools::fs::path& executable,
                                  const std::set<std::string>& operations);
void verifyMachHostedDependencies(std::string_view receiver, std::string_view linked,
                                  std::string_view hostSymbol,
                                  const std::set<std::string>& operations);

}
