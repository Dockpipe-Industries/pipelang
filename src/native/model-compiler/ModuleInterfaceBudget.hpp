// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "syntax.hpp"

#include <map>
#include <set>

namespace pipelang::models {

// Collect nominal identities during binding, before generic specialization.
// Private implementation references belong to the separately linked closure.
class ModuleInterfaceBudget {
public:
    explicit ModuleInterfaceBudget(const std::string& module) : module_(module) {}

    bool owns(const std::string& module) const {
        return module_ == module;
    }

    void reference(const std::string& canonical) {
        if (!canonical.empty() && referenced_.insert(canonical).second)
            pending_.push_back(canonical);
    }

    std::size_t reachableDeclarations(const Program& program) {
        std::map<std::string, const Declaration*> headers;
        for (const auto& owner : program.declarations) {
            if (owns(owner.module))
                headers.emplace(owner.sourceName, &owner);
        }

        std::size_t count = 0;
        while (!pending_.empty()) {
            const auto found = headers.find(pending_.back());
            pending_.pop_back();
            if (found == headers.end())
                continue;
            ++count;
            const auto& owner = *found->second;
            for (const auto& base : owner.interfaces)
                visit(base);
            visitFields(owner.fields);
            visitFields(owner.constants);
            for (const auto& method : owner.methods) {
                if (!method.visible && !method.protectedMember)
                    continue;
                visit(method.result);
                for (const auto& parameter : method.parameters)
                    visit(parameter.type);
            }
        }
        return count;
    }

private:
    void visitFields(const std::vector<Field>& fields) {
        for (const auto& field : fields) {
            if (field.visible || field.protectedMember)
                visit(field.type);
        }
    }

    void visit(const Type& type) {
        reference(type.sourceName);
        for (const auto& argument : type.arguments)
            visit(argument);
    }

    std::string module_;
    std::set<std::string> referenced_;
    std::vector<std::string> pending_;
};

}
