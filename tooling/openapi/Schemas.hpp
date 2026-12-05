// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Documentation.hpp"

namespace pipelang::openapi {

class Schemas {
public:
    Schemas(const tools::Json& model, const Documentation& docs);

    tools::Json json(const std::string& type, const std::string& location, std::size_t depth = 0);
    static tools::Json parameter(const std::string& type, const std::string& location);
    const tools::Json& components() const { return components_; }

private:
    std::map<std::string, const tools::Json*> records_;
    const Documentation& docs_;
    tools::Json components_ = tools::Json::object();
};

}
