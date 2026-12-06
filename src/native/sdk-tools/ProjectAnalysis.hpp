// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SourceProject.hpp"

namespace pipelang::tools {

std::string analyzeProject(const SourceProject& project, const fs::path& repositoryRoot);

}
