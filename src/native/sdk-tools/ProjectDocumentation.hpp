// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SourceProject.hpp"

namespace pipelang::tools {

void publishProjectDocumentation(const SourceLibrarySdk& sdk, const fs::path& projectRoot,
                                 const fs::path& sourceRoot, const fs::path& entry,
                                 const fs::path& sourceLibraries, const fs::path& output,
                                 const std::vector<std::string>& selection);

}
