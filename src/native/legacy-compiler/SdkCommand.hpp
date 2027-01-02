// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <optional>

namespace pipelang::cli {
/// Handle SDK management or dispatch a pinned project command. An empty result
/// means normal execution in the current SDK, including unpinned projects.
std::optional<int> dispatchSdk(int argc, char** argv);
}
