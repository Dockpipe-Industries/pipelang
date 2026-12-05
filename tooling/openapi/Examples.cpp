// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Examples.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace pipelang::openapi {
namespace {

using tools::Json;
using tools::require;

bool matches(const Json& example, const Json& schema, const Json& components, std::size_t depth) {
    if (depth >= 64)
        return false;
    if (schema.contains("$ref")) {
        constexpr std::string_view prefix = "#/components/schemas/";
        const auto reference = schema.at("$ref").get<std::string>();
        return matches(example, components.at(reference.substr(prefix.size())), components, depth + 1);
    }
    if (schema.contains("anyOf")) {
        return std::ranges::any_of(schema.at("anyOf"), [&](const Json& choice) {
            return matches(example, choice, components, depth + 1);
        });
    }

    const auto& type = schema.at("type");
    if (type == "null")
        return example.is_null();
    if (type == "string")
        return example.is_string();
    if (type == "boolean")
        return example.is_boolean();
    if (type == "number")
        return example.is_number();
    if (type == "integer") {
        if (!example.is_number_integer())
            return false;
        if (schema.contains("minimum"))
            return example >= schema.at("minimum") && example <= schema.at("maximum");
        return !example.is_number_unsigned() || example.get<std::uint64_t>() <= std::numeric_limits<std::int64_t>::max();
    }
    if (type == "array") {
        return example.is_array() && std::ranges::all_of(example, [&](const Json& item) {
            return matches(item, schema.at("items"), components, depth + 1);
        });
    }
    const auto& properties = schema.at("properties");
    if (!example.is_object() || example.size() != properties.size())
        return false;
    for (auto property = properties.begin(); property != properties.end(); ++property) {
        const auto value = example.find(property.key());
        if (value == example.end() || !matches(*value, property.value(), components, depth + 1))
            return false;
    }
    return true;
}

void exampleFor(Json& message, const Json& example, const Json& components, const std::string& location) {
    require(message.contains("content"), location + ": no declared JSON content for this example");
    auto& media = message.at("content").at("application/json");
    require(matches(example, media.at("schema"), components, 0), location + ": example disagrees with the checked JSON schema");
    media["example"] = example;
}

}

void addExamples(Json& operation, const Json& schemas, const std::string& authored, const std::string& location) {
    if (authored.empty())
        return;
    Json examples;
    try {
        examples = tools::parseJson(authored, 64U << 10);
    } catch (const std::exception& error) {
        throw std::runtime_error(location + ": invalid JSON example: " + error.what());
    }
    tools::exactObject(examples, {}, {"request", "responses"}, location);
    if (examples.contains("request")) {
        require(operation.contains("requestBody"), location + "/request: no declared request body");
        exampleFor(operation.at("requestBody"), examples.at("request"), schemas, location + "/request");
    }
    if (examples.contains("responses")) {
        const auto& responses = examples.at("responses");
        require(responses.is_object(), location + "/responses: expected examples keyed by declared status");
        for (auto response = responses.begin(); response != responses.end(); ++response) {
            const auto status = response.key();
            const auto at = location + "/responses/" + status;
            require(operation.at("responses").contains(status), at + ": response status was not declared");
            exampleFor(operation.at("responses").at(status), response.value(), schemas, at);
        }
    }
}

}
