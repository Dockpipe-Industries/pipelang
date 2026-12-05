// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Schemas.hpp"

#include <algorithm>
#include <limits>
#include <optional>

namespace pipelang::openapi {
namespace {

using tools::Json;
using tools::require;

std::optional<Json> scalar(const std::string& type) {
    if (type == "string")
        return Json{{"type", "string"}};
    if (type == "bool")
        return Json{{"type", "boolean"}};
    if (type == "int")
        return Json{{"type", "integer"}, {"format", "int64"},
                    {"minimum", std::numeric_limits<std::int64_t>::min()},
                    {"maximum", std::numeric_limits<std::int64_t>::max()}};
    if (type == "uint32")
        return Json{{"type", "integer"}, {"minimum", 0}, {"maximum", 4294967295ULL}};
    if (type == "float")
        return Json{{"type", "number"}, {"format", "double"}};
    if (type == "float32")
        return Json{{"type", "number"}, {"format", "float"}};
    return std::nullopt;
}

std::optional<std::string> itemType(const std::string& type, const std::string& wrapper) {
    const auto prefix = wrapper + '<';
    if (!type.starts_with(prefix) || !type.ends_with('>'))
        return std::nullopt;
    return type.substr(prefix.size(), type.size() - prefix.size() - 1);
}

bool componentCharacter(unsigned char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == '.' ||
           character == '_' || character == '-';
}

}

Schemas::Schemas(const Json& model, const Documentation& docs) : docs_(docs) {
    for (const auto& record : model.at("records")) {
        if (!record.contains("sourceName"))
            continue;
        const auto name = record.at("sourceName").get<std::string>();
        require(records_.emplace(name, &record).second, "checked model repeats record " + name);
    }
}

Json Schemas::parameter(const std::string& type, const std::string& location) {
    const auto result = scalar(type);
    require(result.has_value(), location + ": unsupported HTTP parameter type " + type);
    return result.value();
}

Json Schemas::json(const std::string& type, const std::string& location) {
    return project(type, location, 0).schema;
}

Schemas::Projection Schemas::project(const std::string& type, const std::string& location, std::size_t depth) {
    constexpr std::size_t maximumDepth = 32;
    require(depth < maximumDepth, location + ": checked JSON type exceeds schema depth");
    if (auto primitive = scalar(type))
        return {std::move(*primitive)};
    if (auto item = itemType(type, "Optional")) {
        require(!itemType(*item, "Optional"), location + ": nested nullable values cannot distinguish both layers in JSON");
        auto value = project(*item, location, depth + 1);
        return {Json{{"anyOf", Json::array({std::move(value.schema), Json{{"type", "null"}}})}}, value.height + 1};
    }
    for (const auto& wrapper : {"List", "Array"}) {
        if (auto item = itemType(type, wrapper)) {
            auto value = project(*item, location, depth + 1);
            return {Json{{"type", "array"}, {"items", std::move(value.schema)}}, value.height + 1};
        }
    }

    const auto record = records_.find(type);
    require(record != records_.end() && !type.empty() && std::ranges::all_of(type, componentCharacter),
            location + ": unsupported checked JSON type " + type);
    const auto knownHeight = heights_.find(type);
    if (knownHeight != heights_.end()) {
        require(knownHeight->second < maximumDepth - depth, location + ": checked JSON type exceeds schema depth");
    } else {
        require(!components_.contains(type), location + ": recursive checked JSON types are unsupported");
        components_[type] = Json::object();
        Json properties = Json::object();
        Json required = Json::array();
        std::size_t height = 0;
        for (const auto& field : record->second->at("fields")) {
            const auto name = field.at("name").get<std::string>();
            const auto fieldType = field.at("type").get<std::string>();
            auto value = project(fieldType, location + " (" + type + "." + name + ")", depth + 1);
            height = std::max(height, value.height + 1);
            properties[name] = std::move(value.schema);
            const auto description = Documentation::section(docs_.find(type + "." + name), "summary");
            if (!description.empty())
                properties[name]["description"] = description;
        }
        for (auto field = properties.begin(); field != properties.end(); ++field)
            required.push_back(field.key());
        Json schema{{"type", "object"}, {"properties", std::move(properties)}, {"additionalProperties", false}};
        if (!required.empty())
            schema["required"] = std::move(required);
        const auto description = Documentation::section(docs_.find(type), "summary");
        if (!description.empty())
            schema["description"] = description;
        components_[type] = std::move(schema);
        heights_.emplace(type, height);
    }
    return {Json{{"$ref", "#/components/schemas/" + type}}, heights_.at(type)};
}

}
