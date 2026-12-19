// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "syntax.hpp"

namespace pipelang::models {

// Link a closed, caller-supplied graph without accessing files or the network.
Program linkModules(const std::vector<ModuleSource>& sources, const std::string& entry,
                    bool objectSyntax = false, bool projectSyntax = false,
                    bool standaloneJsonCodecs = false);

Program linkModuleHeaders(const std::vector<ModuleSource>& sources, const std::string& entry,
                          const std::string& module);

// Bind independent value declarations with the consumer's nominal identities.
Program linkStaticUnit(const std::vector<ModuleSource>& sources, const std::string& entry,
                       const Program& consumer);

// Resolve explicit closed generic applications into ordinary owned-value ASTs.
// The ordinary checker remains responsible for all concrete expression semantics.
void normalizeComposition(Program& program);

// Specialize generic instance calls on demand from the ordinary typed checker.
// Failed discovery trials never retain partially checked semantic metadata.
void normalizeAndCheckComposition(Program& program);

// Clone all mutable expression trees before independent semantic checking.
Declaration cloneDeclaration(const Declaration& declaration);

}
