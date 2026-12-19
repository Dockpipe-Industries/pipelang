// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryProjectionTypes.h"

namespace callback_projection_proof {
class TemporaryProbePort {
public:
    virtual ~TemporaryProbePort() = default;
    virtual Status ping(std::stop_token token) = 0;
};
}
