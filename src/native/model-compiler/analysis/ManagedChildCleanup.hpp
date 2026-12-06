// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../CheckedProgram.hpp"

namespace pipelang::models {

enum class ManagedChildProblem { MissingStop, UncheckedStop };

struct ManagedChildFinding {
    ManagedChildProblem problem;
    std::size_t offset;
    std::optional<std::size_t> relatedOffset;
};

using CheckedMethods = std::map<std::string, const Method*>;

std::vector<ManagedChildFinding> checkManagedChildCleanup(const Method& method, const CheckedMethods& methods);

}
