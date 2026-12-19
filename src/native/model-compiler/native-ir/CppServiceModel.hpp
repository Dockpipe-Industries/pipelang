// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "CppService.hpp"

#include <algorithm>
#include <string_view>

namespace pipelang::models::native_ir::service {

inline const Declaration& findType(const Program& program, std::string_view name)
{
    for (const auto& type : program.declarations) {
        if (type.name == name || (!type.generatedObjectFacet && type.sourceName == name))
            return type;
    }
    throw std::runtime_error("unknown service type " + std::string(name));
}

inline const Method& lookup(const Program& program, const Declaration& type, std::string_view name)
{
    const auto matches = [&](const Method& method) {
        return !method.constructor && !method.staticMethod && method.visible &&
            (method.sourceName.empty() ? method.name : method.sourceName) == name;
    };
    const auto count = std::ranges::count_if(type.methods, matches);
    if (!count && !type.baseClass.empty())
        return lookup(program, findType(program, type.baseClass), name);
    tools::require(count == 1, "expected one service operation " + std::string(name));
    const auto& method = *std::ranges::find_if(type.methods, matches);
    tools::require(!method.asynchronous && method.typeParameters.empty() && method.result.name == "Result" &&
        method.result.arguments.size() == 2, "service operation requires a synchronous typed result");
    return method;
}

}
