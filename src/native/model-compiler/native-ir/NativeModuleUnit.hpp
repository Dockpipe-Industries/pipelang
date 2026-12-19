// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../composition.hpp"
#include "../ResourceBudget.hpp"
#include "../../support/support.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace pipelang::models::native_ir {

// Bind one imported source module against its own closed dependencies. The
// consumer sees the exact authored class headers, including private members,
// initializers and inheritance. Both sides use the consumer's nominal IDs.
// Only the complete definitions enter checking, specialization and lowering.
class NativeModuleUnit {
public:
    static Program bind(const std::vector<ModuleSource>& sources, const std::string& entry,
                        const std::string& module)
    {
        tools::require(module != entry, "module unit cannot supply the project entry");
        auto headers = sources;
        std::map<std::string, std::set<std::string>> imports;
        std::size_t expressions = 0;
        for (auto& fragment : headers) {
            const auto parsed = parse(fragment.source, true, 32, true);
            tools::require(!budgetExceeded(expressions, parsed.expressionCount, resourceBudget().expressions),
                           "aggregate module expression resource budget exceeded; configure expressions");
            expressions += parsed.expressionCount;
            auto& dependencies = imports[fragment.name];
            dependencies.insert(parsed.imports.begin(), parsed.imports.end());
            for (const auto& owner : parsed.declarations) {
                tools::require(owner.jsonNaming.empty(), "module units do not support generated JSON declarations");
                if (fragment.name == module && owner.kind == "Class")
                    retainSignatures(fragment.source, owner);
            }
        }
        tools::require(imports.contains(module), "module unit must name an imported module");
        auto consumer = linkModules(headers, entry, true, true, true);

        std::set<std::string> closure{module};
        std::vector<std::string> pending{module};
        while (!pending.empty()) {
            const auto current = pending.back();
            pending.pop_back();
            for (const auto& dependency : imports.at(current)) {
                if (closure.insert(dependency).second)
                    pending.push_back(dependency);
            }
        }
        std::vector<ModuleSource> library;
        for (const auto& source : sources) {
            if (closure.contains(source.name))
                library.push_back(source);
        }
        auto bound = linkStaticUnit(library, module, consumer);
        std::map<std::string, Declaration*> definitions;
        for (auto& owner : bound.declarations) {
            if (owner.module == module)
                definitions.emplace(owner.name, &owner);
        }
        for (auto& owner : consumer.declarations) {
            if (owner.module != module)
                continue;
            const auto match = definitions.find(owner.name);
            tools::require(match != definitions.end() && match->second->sourceName == owner.sourceName,
                           "module unit declaration identity mismatch");
            owner = std::move(*match->second);
            definitions.erase(match);
        }
        tools::require(definitions.empty(), "module unit has unbound declarations");
        return consumer;
    }

private:
    static void retainSignatures(std::string& source, const Declaration& owner)
    {
        for (const auto& method : owner.methods) {
            if (method.endOffset == 0)
                continue;
            // Preserve byte offsets for diagnostics. Only parser-owned body
            // ranges are replaced, including expression-bodied methods.
            const auto begin = method.bodyOffset;
            const auto end = method.endOffset;
            tools::require(begin < end && end - begin >= 2 && end <= source.size(),
                           "invalid method range in module unit");
            source[begin] = '{';
            std::fill(source.begin() + begin + 1, source.begin() + end - 1, ' ');
            source[end - 1] = '}';
        }
    }
};

}
