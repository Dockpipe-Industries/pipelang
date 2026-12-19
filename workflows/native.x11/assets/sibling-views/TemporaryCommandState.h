// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
struct Device;
struct Pool;
struct Command {
    Device* device = nullptr;
    Pool* pool = nullptr;
    bool active = false;
};
