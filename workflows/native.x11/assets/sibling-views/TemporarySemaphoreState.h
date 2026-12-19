// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
struct Device;
struct Semaphore {
    Device* device = nullptr;
    bool open = false;
};
