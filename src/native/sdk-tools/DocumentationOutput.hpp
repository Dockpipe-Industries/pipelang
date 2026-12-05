// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <filesystem>
#include <memory>
#include <string_view>

namespace pipelang::tools {

class DocumentationOutput final {
public:
    explicit DocumentationOutput(const std::filesystem::path& destination);
    ~DocumentationOutput();

    DocumentationOutput(const DocumentationOutput&) = delete;
    DocumentationOutput& operator=(const DocumentationOutput&) = delete;

    void write(std::string_view bytes) const;

private:
    class Directory;
    std::filesystem::path path_;
    std::unique_ptr<Directory> directory_;
};

}
