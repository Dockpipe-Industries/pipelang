// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Type.hpp"
#include <set>

namespace pipelang::models {

struct MethodConstraint {
    Type parameter;
    Type contract;
    std::size_t offset;
    std::string module = {};
    std::string path = {};
    std::set<std::string> receivers = {};
};

}
