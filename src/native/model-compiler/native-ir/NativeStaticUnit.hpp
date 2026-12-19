// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../CheckedProgram.hpp"
#include "NativeModuleUnit.hpp"
#include "../composition.hpp"
#include "../../support/support.hpp"
#include "../ProgramTypeUsage.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace pipelang::models::native_ir {

// Keep the library front end independent. Only the public signatures enter
// the consumer's source budget. Both graphs share the final native linker.
class NativeStaticUnit {
    struct Fragment {
        const ModuleSource& source;
        std::vector<std::string> imports;
    };

    std::map<std::string, std::vector<Fragment>> values_;
    std::map<std::string, Fragment> units_;
    std::vector<ModuleSource> application_;
    std::map<std::string, std::string> selected_;

public:
    static CheckedProgram project(const std::vector<ModuleSource>& sources, const std::string& entry,
                                  const std::vector<std::string>& selectors, const std::string& method,
                                  const std::string& moduleUnit, bool bounded,
                                  const std::vector<std::string>& part)
    {
        NativeStaticUnit index;
        std::set<std::string> requested;
        std::vector<std::vector<std::string>> groups;
        for (const auto& selector : selectors) {
            auto& group = groups.emplace_back();
            std::size_t start = 0;
            while (true) {
                const auto end = selector.find(',', start);
                const auto member = selector.substr(start, end - start);
                tools::require(!member.empty() && requested.size() < 16, "expected up to 16 static unit classes");
                tools::require(requested.insert(member).second, "duplicate static unit selector");
                group.push_back(member);
                if (end == std::string::npos)
                    break;
                start = end + 1;
            }
        }
        for (const auto& source : sources)
            index.add(source, requested, method);
        tools::require(index.selected_.size() == requested.size(), "static unit requires one reachable source fragment");
        auto program = moduleUnit.empty()
            ? linkModules(index.application_, entry, true, true, true)
            : NativeModuleUnit::bind(index.application_, entry, moduleUnit, bounded, part);
        for (auto& group : groups) {
            for (auto& name : group)
                name = index.selected_.at(name);
            const auto checked = index.check(group, program);
            for (const auto& name : group)
                program.nativeUnits.emplace(name, checked);
        }
        std::vector<std::string> exports;
        for (const auto& declaration : program.declarations) {
            if (declaration.modelDeclared)
                exports.push_back(declaration.sourceName);
        }
        return CheckedProgram::complete(std::move(program), true, std::move(exports));
    }

private:
    void add(const ModuleSource& source, const std::set<std::string>& requested, const std::string& method)
    {
        auto parsed = parse(source.source, true, 32, true);
        if (parsed.declarations.size() == 1 && parsed.compositions.empty()) {
            const auto& owner = parsed.declarations.front();
            const auto name = source.name + "." + owner.name;
            if (requested.contains(name) || requested.contains(source.name)) {
                const auto& selector = requested.contains(name) ? name : source.name;
                tools::require(selected_.emplace(selector, name).second,
                               "static unit selector must identify exactly one class");
                tools::require(method.substr(0, method.rfind('.')) != name,
                               "static unit cannot supply the consuming project entry");
                tools::require(parsed.module == source.name && owner.kind == "Class" && owner.fields.empty() &&
                               owner.constants.empty() && owner.baseClass.empty() && owner.interfaces.empty() &&
                               owner.typeParameters.empty(),
                               "static unit requires one fieldless ordinary class or pure model");
                tools::require(units_.emplace(name, Fragment{source, parsed.imports}).second,
                               "duplicate static unit class");
                application_.push_back({source.name, contract(parsed, owner), source.path});
                return;
            }
        }
        if (parsed.compositions.empty() && std::all_of(parsed.declarations.begin(), parsed.declarations.end(),
                [](const Declaration& type) {
                    return (type.kind == "Record" || type.kind == "Enum") && type.methods.empty() &&
                           type.typeParameters.empty() && !type.modelDeclared;
                }))
            values_[source.name].push_back({source, std::move(parsed.imports)});
        application_.push_back(source);
    }

    std::shared_ptr<const CheckedProgram> check(const std::vector<std::string>& members,
                                                const Program& consumer) const
    {
        std::vector<ModuleSource> library;
        std::vector<std::string> pending;
        for (const auto& name : members) {
            const auto& unit = units_.at(name);
            library.push_back(unit.source);
            pending.insert(pending.end(), unit.imports.begin(), unit.imports.end());
            pending.push_back(unit.source.name);
        }
        std::set<std::string> visited;
        while (!pending.empty()) {
            const auto module = pending.back();
            pending.pop_back();
            if (!visited.insert(module).second || !values_.contains(module))
                continue;
            for (const auto& value : values_.at(module)) {
                library.push_back(value.source);
                pending.insert(pending.end(), value.imports.begin(), value.imports.end());
            }
        }
        auto program = linkStaticUnit(library, library.front().name, consumer);
        std::vector<std::string> models;
        for (const auto& declaration : program.declarations) {
            if (declaration.modelDeclared)
                models.push_back(declaration.sourceName);
        }
        auto checked = std::make_shared<const CheckedProgram>(
            CheckedProgram::complete(std::move(program), true, std::move(models)));
        const auto& definition = checked->definition();
        std::set<std::string> values;
        for (const auto& declaration : definition.declarations) {
            if (declaration.kind == "Record" || declaration.kind == "Enum")
                values.insert(declaration.name);
        }
        for (const auto& owner : definition.declarations) {
            if (owner.kind != "Class")
                continue;
            // The generated object facet normalizes nested pure calls through
            // its own this receiver. That receiver never crosses the boundary.
            tools::require(!programUsesType(definition, owner.name, owner.generatedObjectFacet),
                           "static unit cannot transport object references: " + owner.sourceName);
            for (const auto& method : owner.methods) {
                if (method.constructor || !method.visible)
                    continue;
                if (method.result.name != "void")
                    requireValue(method.result, values);
                for (const auto& parameter : method.parameters)
                    requireValue(parameter.type, values);
            }
        }
        return checked;
    }

    static bool boundaryValue(const Type& type, const std::set<std::string>& values)
    {
        if ((type.name == "Array" || type.name == "Optional") && type.arguments.size() == 1)
            return boundaryValue(type.arguments.front(), values);
        if (type.name == "Result" && type.arguments.size() == 2)
            return boundaryValue(type.arguments.front(), values) && boundaryValue(type.arguments.back(), values);
        return type.arguments.empty() && (values.contains(type.name) || type.name == "int" || type.name == "uint32" ||
            type.name == "float" || type.name == "float32" ||
            type.name == "bool" || type.name == "string" || type.name == "ByteBuffer" ||
            type.name == "CancellationToken");
    }

    static void requireValue(const Type& type, const std::set<std::string>& values)
    {
        tools::require(boundaryValue(type, values), "unsupported static unit value type: " + type.text());
    }


    static std::string contract(const Program& parsed, const Declaration& owner)
    {
        std::string source = "module " + parsed.module + ";\n";
        for (const auto& module : parsed.imports)
            source += "import " + module + ";\n";
        source += owner.modelDeclared ? "public model Class " : "public Class ";
        source += owner.name + " {\n";
        std::set<std::string> exports;
        for (const auto& method : owner.methods) {
            if (method.constructor && method.endOffset == 0)
                continue;
            if (owner.modelDeclared) {
                tools::require(method.pure && !method.staticMethod && !method.constructor &&
                               !method.asynchronous && !method.virtualMethod && !method.overrideMethod &&
                               method.typeParameters.empty(), "fieldless model units require pure methods");
            } else {
                tools::require(method.staticMethod && !method.constructor && !method.asynchronous &&
                               method.typeParameters.empty(), "static unit requires synchronous static methods");
            }
            if (!method.visible)
                continue;
            tools::require(exports.insert(method.name).second, "static unit exports must have distinct names");
            source += owner.modelDeclared ? "    public " : "    public static ";
            if (method.pure)
                source += "pure ";
            source += method.result.displayText() + " " + method.name + "(";
            bool first = true;
            for (const auto& parameter : method.parameters) {
                if (!first)
                    source += ", ";
                source += parameter.type.displayText() + " " + parameter.name;
                first = false;
            }
            // An internal signature only. The importer never emits this body.
            source += ") {}\n";
        }
        tools::require(!exports.empty(), "static unit has no public methods");
        return source + "}\n";
    }
};

}
