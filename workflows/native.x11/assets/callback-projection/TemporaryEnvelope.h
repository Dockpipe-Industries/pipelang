// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryProjectionTypes.h"

namespace callback_projection_proof {
struct TemporaryEnvelope {
    Callback callback;
    std::exception_ptr primary;
    std::vector<std::exception_ptr> faults;
};
}
