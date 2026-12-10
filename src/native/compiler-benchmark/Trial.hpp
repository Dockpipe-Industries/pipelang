// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Fixture.hpp"

namespace pipelang::benchmark {
struct Trial {
    fs::path directory;
    fs::path workingDirectory;
    fs::path standardInput;
    fs::path expectedOutput;
    fs::path program;
    fs::path cache;
    std::map<std::string, std::string> environment;
    std::vector<std::string> command;
    std::vector<std::pair<int, std::int64_t>> expectedValues;
    unsigned seconds;
    bool analyze;
};

Json measure(const fs::path& runner, const Trial& trial);
int runCommand(const fs::path& planPath);
Json inventory(const fs::path& root, const fs::path& executable = {});
std::string normalizeNewline(std::string text);
}
