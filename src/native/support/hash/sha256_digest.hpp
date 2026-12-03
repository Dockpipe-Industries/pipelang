// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <filesystem>
#include <iosfwd>
#include <string>
#include <string_view>

namespace pipelang::hash {

std::string sha256(std::string_view bytes);
std::string sha256(std::istream& input, const std::filesystem::path& path);

}
