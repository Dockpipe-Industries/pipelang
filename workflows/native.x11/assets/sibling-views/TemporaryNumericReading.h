// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "TemporaryFenceReading.h"

struct NumericReading {
    float float32[4];
    unsigned uint32;
    FenceReading samples[3];
};
