// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "result.hpp"

namespace pipelang::native_app_v19 {

/// Expected refusal of explicitly selected native callback interoperability.
/// Generated compatibility methods map this failure to their declared error code.
class HostedCallbackProjectionFailure final : public model::ExecutionFailure {
public:
    using model::ExecutionFailure::ExecutionFailure;
};

}
