// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <pipelang/workspace/files/FileIo.hpp>
#include <pipelang/workspace/primitives/WorkspacePath.hpp>
#include <chrono>
#include <functional>

namespace pipelang::workspace {

using DirectoryVisitor = std::function<void(const std::string&, const Metadata&)>;

void scanDirectory(Descriptor directory,
    const Metadata& before,
    const Cancellation& cancelled,
    const DirectoryVisitor& visit,
    std::chrono::steady_clock::time_point deadline);

}
