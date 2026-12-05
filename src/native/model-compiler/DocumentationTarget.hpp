// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Type.hpp"

namespace pipelang::models {

struct DocumentationTarget {
    std::string name;
    std::vector<std::string> typeParameters;
    std::optional<std::vector<Type>> parameters;
};

DocumentationTarget parseDocumentationTarget(const std::string& spelling);

}
