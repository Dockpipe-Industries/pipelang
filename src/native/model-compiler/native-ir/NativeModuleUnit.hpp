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
                        const std::string& module, bool bounded, const std::vector<std::string>& part)
    {
        tools::require(module != entry, "module unit cannot supply the project entry");
        tools::require(part.size() <= resourceBudget().declarations, "module part exceeds declaration budget");
        std::set<std::string> selected(part.begin(), part.end());
        tools::require(selected.size() == part.size(), "duplicate module part selector");
        std::set<std::string> matched;
        bool hasPrimaryBody = false;
        auto headers = sources;
        std::vector<ModuleSource> primary;
        std::vector<ModuleSource> secondary;
        std::map<std::string, std::set<std::string>> imports;
        std::size_t implementationExpressions = 0;
        std::size_t applicationExpressions = 0;
        for (auto& fragment : headers) {
            const auto parsed = parse(fragment.source, true, 32, true);
            auto& expressions = bounded && fragment.name == module
                ? implementationExpressions : applicationExpressions;
            tools::require(!budgetExceeded(expressions, parsed.expressionCount, resourceBudget().expressions),
                           "aggregate module expression resource budget exceeded; configure expressions");
            expressions += parsed.expressionCount;
            auto& dependencies = imports[fragment.name];
            dependencies.insert(parsed.imports.begin(), parsed.imports.end());
            if (!part.empty()) {
                primary.push_back(fragment);
                secondary.push_back(fragment);
            }
            for (const auto& owner : parsed.declarations) {
                tools::require(owner.jsonNaming.empty(), "module units do not support generated JSON declarations");
                if (fragment.name != module || owner.kind != "Class")
                    continue;
                retainSignatures(fragment.source, owner);
                if (part.empty())
                    continue;

                // Keep the authored implementation in exactly one group. Both
                // groups see the other group's full declaration at its origin.
                const bool inPart = selected.contains(owner.name);
                if (inPart)
                    matched.insert(owner.name);
                else if (std::any_of(owner.methods.begin(), owner.methods.end(),
                                     [](const Method& method) { return method.endOffset != 0; }))
                    hasPrimaryBody = true;
                auto& other = inPart ? primary.back() : secondary.back();
                retainSignatures(other.source, owner);
            }
        }
        tools::require(imports.contains(module), "module unit must name an imported module");
        tools::require(matched == selected, "module part must name a class in the selected module");
        tools::require(part.empty() || hasPrimaryBody, "module part must leave a primary implementation");
        auto consumer = bounded
            ? linkModuleHeaders(headers, entry, module)
            : linkModules(headers, entry, true, true, true);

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
        std::map<std::string, Declaration> definitions;
        auto bindGroup = [&](const std::vector<ModuleSource>& group, bool inPart) {
            std::vector<ModuleSource> library;
            for (const auto& source : group) {
                if (closure.contains(source.name))
                    library.push_back(source);
            }
            auto bound = linkStaticUnit(library, module, consumer);
            for (auto& owner : bound.declarations) {
                if (owner.module != module)
                    continue;
                const auto local = owner.sourceName.substr(module.size() + 1);
                if (selected.contains(local) != inPart)
                    continue;
                const auto identity = owner.name;
                tools::require(definitions.emplace(identity, std::move(owner)).second,
                               "duplicate module unit definition");
            }
        };
        if (part.empty()) {
            bindGroup(sources, false);
        } else {
            bindGroup(primary, false);
            bindGroup(secondary, true);
        }
        for (auto& owner : consumer.declarations) {
            if (owner.module != module)
                continue;
            const auto match = definitions.find(owner.name);
            tools::require(match != definitions.end() && match->second.sourceName == owner.sourceName,
                           "module unit declaration identity mismatch");
            owner = std::move(match->second);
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
