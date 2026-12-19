// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryMeter.h"

namespace instrument {
class MeterFacade final {
public:
    static Reading<std::optional<float>> measure(const Calibration& calibration,
        const Reader& reader);
    static Reading<float> first(const Calibration& calibration,
        const Samples& samples);
};
}
