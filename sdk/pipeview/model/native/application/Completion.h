// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "Exit.h"
#include <string>

namespace native_app {
struct Completion {
    Exit state = Exit::failure;
    std::string message;
    std::string output;
};
}
