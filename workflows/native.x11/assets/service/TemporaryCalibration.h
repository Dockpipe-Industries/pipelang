// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

namespace meter {
struct Calibration {
    float gain;
    float offset;
    bool operator==(const Calibration &) const = default;
};
}
