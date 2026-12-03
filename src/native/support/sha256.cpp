// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "support.hpp"
#include "sha256_digest.hpp"

#include <fstream>

namespace pipelang::tools {

std::string sha256(std::string_view bytes) {
    return hash::sha256(bytes);
}

std::string fileHash(const fs::path& path) {
    regularFile(path);
    std::ifstream input(path, std::ios::binary);
    require(input.good(), "cannot open hash input: " + path.string());
    return hash::sha256(input, path);
}

}
