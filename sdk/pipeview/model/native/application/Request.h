// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include <string>
#include <vector>

namespace native_app {
struct Request {
    std::vector<std::string> argv;
    int seconds;
};
}
