// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace pipelang::models {

struct DocumentationReference {
    std::string spelling;
    std::size_t offset;
    std::size_t length;
};

struct DocumentationSection {
    std::string kind;
    std::string name;
    std::string text;
    std::size_t offset;
    std::vector<DocumentationReference> references;
};

std::vector<DocumentationSection> parseDocumentationMarkup(
    std::string_view text, const std::vector<std::size_t>& sourceOffsets);

}
