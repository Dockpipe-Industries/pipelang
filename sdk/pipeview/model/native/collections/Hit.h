// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "Rect.h"

namespace {
struct Hit {
    Rect bounds;
    int control;
    int observation = -1;
};
}
