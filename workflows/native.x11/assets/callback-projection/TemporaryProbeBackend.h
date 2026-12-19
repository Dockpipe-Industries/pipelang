// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryProbePort.h"

namespace callback_projection_proof {
class TemporaryProbeBackend final : public TemporaryProbePort {
public:
    Status ping(std::stop_token token) override
    {
        if (token.stop_requested())
            return Status::Cancelled("port cancelled");
        return Status::Success({});
    }
};
}
