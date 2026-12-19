// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "TemporaryCommandState.h"
#include <array>
struct Pool {
    Device* device = nullptr;
    bool open = false;
    std::array<Command,2> commands;
};
