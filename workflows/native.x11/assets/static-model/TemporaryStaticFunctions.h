// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "TemporaryStaticInput.h"
#include <pipelang/model/cancellation.hpp>

class TemporaryStaticFunctions {
public:
#if defined(TEMPORARY_INSTANCE_STATIC_API)
    double Value(const TemporaryStaticInput& input);
#else
    static double Value(const TemporaryStaticInput& input);
#endif
    static TemporaryStaticInput Echo(const TemporaryStaticInput& input);
    static double Cancel(double input, pipelang::model::CancellationToken token);
    static double Budget(double input);
    static double Fatal(double input) noexcept;
};
