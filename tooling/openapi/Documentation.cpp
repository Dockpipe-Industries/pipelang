// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Documentation.hpp"

namespace pipelang::openapi {
namespace {

using tools::Json;
using tools::require;

void checkProvenance(const Json& graph, const Json& bindings) {
    const auto& provenance = graph.at("provenance");
    const auto& project = bindings.at("project");
    require(provenance.at("sdk_manifest_sha256") == bindings.at("sdk_manifest_sha256"),
            "documentation and checked bindings use different SDK manifests");
    require(graph.at("entry") == project.at("entry"),
            "documentation and checked bindings use different entry modules");
    const auto selected = project.at("closure_sources").get<std::set<std::string>>();
    Json closure = Json::array();
    for (const auto& row : project.at("index")) {
        if (selected.contains(row.at("path").get<std::string>()))
            closure.push_back({{"path", row.at("path")}, {"sha256", row.at("sha256")}});
    }
    require(provenance.at("closure_sha256").get<std::string>() == tools::sha256(tools::canonical(closure)),
            "documentation and checked bindings describe different source bytes");
    if (project.contains("source_libraries")) {
        auto pins = project.at("source_libraries");
        for (auto& pin : pins)
            pin.erase("root");
        require(provenance.at("source_libraries_sha256").get<std::string>() == tools::sha256(tools::canonical(pins)),
                "documentation and checked bindings use different source libraries");
    } else {
        require(!provenance.contains("source_libraries_sha256"),
                "documentation has source-library provenance missing from the checked bindings");
    }
}

}

Documentation::Documentation(const Json& graph, const Json& bindings) {
    require(graph.at("protocol") == "pipelang.documentation-graph.v1", "unsupported documentation graph version");
    require(graph.at("complete") == true && graph.at("diagnostics").empty(),
            "documentation graph must be complete");
    require(graph.at("selection").is_array() && !graph.at("selection").empty(),
            "documentation graph requires an explicit public selection");
    checkProvenance(graph, bindings);
    const auto& rows = graph.at("symbols");
    require(rows.is_array(), "documentation symbols must be an array");
    for (const auto& row : rows) {
        const auto id = tools::text(row.at("id"), "documentation symbol identity", 4096);
        require(symbols_.emplace(id, &row).second, "duplicate documentation symbol " + id);
        if (row.at("kind") == "method") {
            for (const auto& alias : row.at("checked_identities")) {
                const auto identity = tools::text(alias, "checked method identity", 4096);
                require(methods_.emplace(identity, &row).second, "ambiguous checked method identity " + identity);
            }
        }
    }
}

const Json* Documentation::find(const std::string& identity) const {
    const auto entry = symbols_.find(identity);
    if (entry == symbols_.end())
        return nullptr;
    return entry->second;
}

const Json& Documentation::method(const std::string& owner, const Json& checkedOwner, const Json& checkedMethod,
                                  const std::string& location) const {
    auto identity = checkedOwner.at("name").get<std::string>() + "." + checkedMethod.at("name").get<std::string>() + "(";
    const auto& parameters = checkedMethod.at("parameters");
    for (std::size_t index = 0; index < parameters.size(); ++index) {
        if (index != 0)
            identity += ',';
        identity += parameters[index].at("type").get<std::string>();
    }
    identity += ')';
    const auto entry = methods_.find(identity);
    require(entry != methods_.end() && entry->second->at("owner").get<std::string>() == owner,
            location + ": selected handler is missing from the checked documentation graph");
    return *entry->second;
}

std::string Documentation::section(const Json* symbol, const std::string& kind, const std::string& name) {
    if (symbol == nullptr)
        return {};
    for (const auto& part : symbol->at("documentation")) {
        if (part.at("kind").get<std::string>() == kind && part.at("name").get<std::string>() == name)
            return part.at("text").get<std::string>();
    }
    return {};
}

std::string Documentation::source(const Json& symbol) {
    return symbol.at("path").get<std::string>() + ":" + std::to_string(symbol.at("offset").get<std::size_t>());
}

}
