// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryResult.h"
#include <exception>
#include <functional>
#include <stop_token>
#include <variant>
#include <vector>

namespace callback_projection_proof {
using Status = Result<std::monostate>;
using Callback = std::function<void(std::stop_token)>;
}
