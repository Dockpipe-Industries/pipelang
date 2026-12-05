// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "support.hpp"

namespace pipelang::openapi {

class Documentation {
public:
    Documentation(const tools::Json& graph, const tools::Json& bindings);

    const tools::Json* find(const std::string& identity) const;
    const tools::Json& method(const std::string& owner, const tools::Json& checkedOwner,
                             const tools::Json& checkedMethod, const std::string& location) const;

    static std::string section(const tools::Json* symbol, const std::string& kind, const std::string& name = {});
    static std::string source(const tools::Json& symbol);

private:
    std::map<std::string, const tools::Json*> symbols_;
    std::map<std::string, const tools::Json*> methods_;
};

}
