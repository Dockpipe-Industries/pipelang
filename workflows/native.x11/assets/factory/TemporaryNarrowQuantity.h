// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryQuantity.h"

namespace measurements {
class NarrowQuantity final {
public:
    static Outcome<NarrowQuantity> Create(float value);

private:
    explicit NarrowQuantity(bool value) : value_(value) {
    }
    bool value_;
};
}
