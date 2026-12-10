// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../support/support.hpp"

namespace pipelang::benchmark {
using tools::Json;
namespace fs = std::filesystem;

enum class Language { pipe, go, rust, cxx };

struct Fixture {
    std::string id;
    int locals;
    bool multipleFiles;
};

std::string languageName(Language language);
void writeFixture(const Fixture& fixture, Language language, const fs::path& source,
                  bool edited);
std::int64_t expectedValue(const Fixture& fixture, int input, bool edited);
}
