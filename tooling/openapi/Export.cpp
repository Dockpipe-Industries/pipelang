// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Export.hpp"
#include "Examples.hpp"
#include "Schemas.hpp"

#include <stdexcept>

namespace pipelang::openapi {
namespace {

using tools::Json;
using tools::require;

std::string member(const Json& object, const char* name, const std::string& location) {
    return tools::text(object.at(name), location + "/" + name, 1024);
}

bool identifier(std::string_view name) {
    if (name.empty())
        return false;
    const auto alphabet = [](unsigned char value) {
        return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') || value == '_';
    };
    return alphabet(name.front()) && std::ranges::all_of(name.substr(1), [&](unsigned char value) {
        return alphabet(value) || (value >= '0' && value <= '9');
    });
}

struct PathTemplate {
    std::string shape;
    std::set<std::string> parameters;
};

PathTemplate parsePath(const std::string& path, const std::string& location) {
    require(path.starts_with('/'), location + ": expected an absolute route path");
    PathTemplate result;
    if (path == "/") {
        result.shape = path;
        return result;
    }
    auto remaining = std::string_view(path).substr(1);
    for (;;) {
        const auto separator = remaining.find('/');
        const auto segment = remaining.substr(0, separator);
        result.shape += '/';
        if (segment.starts_with('{') && segment.ends_with('}')) {
            const auto name = segment.substr(1, segment.size() - 2);
            require(identifier(name) && result.parameters.emplace(name).second,
                    location + ": invalid or repeated path template parameter");
            result.shape += "{}";
        } else {
            constexpr std::string_view literals = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
            require(!segment.empty() && segment != "." && segment != ".." &&
                        segment.find_first_not_of(literals) == std::string_view::npos,
                    location + ": unsupported route path segment");
            result.shape += segment;
        }
        if (separator == std::string_view::npos)
            break;
        remaining.remove_prefix(separator + 1);
    }
    return result;
}

bool overlaps(std::string_view left, std::string_view right) {
    if (left.find("{}") == std::string_view::npos || right.find("{}") == std::string_view::npos)
        return false;
    for (;;) {
        const auto leftEnd = left.find('/');
        const auto rightEnd = right.find('/');
        const auto leftSegment = left.substr(0, leftEnd);
        const auto rightSegment = right.substr(0, rightEnd);
        if (leftSegment != rightSegment && leftSegment != "{}" && rightSegment != "{}")
            return false;
        if (leftEnd == std::string_view::npos || rightEnd == std::string_view::npos)
            return leftEnd == rightEnd;
        left.remove_prefix(leftEnd + 1);
        right.remove_prefix(rightEnd + 1);
    }
}

const Json& owner(const Json& model, const std::string& name) {
    for (const auto* category : {"interfaces", "sourceInterfaces", "classes", "objects"}) {
        for (const auto& declaration : model.at(category)) {
            if (declaration.value("sourceName", std::string{}) == name)
                return declaration;
        }
    }
    throw std::runtime_error("/service/symbol: checked type was not found");
}

const Json& handler(const Json& service, const std::string& name, const std::string& location) {
    const Json* match = nullptr;
    for (const auto& candidate : service.at("methods")) {
        if (candidate.value("sourceName", candidate.at("name").get<std::string>()) != name)
            continue;
        require(match == nullptr, location + ": overloaded route handlers are unsupported");
        match = &candidate;
    }
    require(match != nullptr, location + ": public checked method was not found");
    require(!match->at("async").get<bool>(), location + ": asynchronous route contracts are unsupported");
    return *match;
}

std::string takeArgument(std::map<std::string, std::string>& types, const std::string& name,
                         const std::string& location) {
    const auto value = types.extract(name);
    require(!value.empty(), location + ": unknown or repeated handler parameter " + name);
    return value.mapped();
}

Json content(const Json& entry, const std::string& type, Schemas& schemas,
             const std::string& location, const char* typeMember) {
    require(member(entry, "mediaType", location) == "application/json",
            location + "/mediaType: only application/json is supported for typed entities");
    return {{"application/json", {{"schema", schemas.json(type, location + "/" + typeMember)}}}};
}

void addParameters(Json& operation, const Json& route, const Json& documentation, std::map<std::string, std::string>& types,
                   std::set<std::string> pathVariables, const std::string& location) {
    const auto& parameters = route.at("parameters");
    require(parameters.is_array() && parameters.size() <= 32, location + ": expected up to 32 parameters");
    std::map<std::pair<std::string, std::string>, Json> selected;
    for (std::size_t index = 0; index < parameters.size(); ++index) {
        const auto& parameter = parameters[index];
        const auto pointer = location + "/" + std::to_string(index);
        tools::exactObject(parameter, {"in", "name", "argument", "required"}, {}, pointer);
        const auto name = member(parameter, "name", pointer);
        const auto placement = member(parameter, "in", pointer);
        require(identifier(name) && (placement == "path" || placement == "query"),
                pointer + ": expected a named path or query parameter");
        require(parameter.at("required").is_boolean(), pointer + "/required: expected a boolean");
        const bool required = parameter.at("required").get<bool>();
        require(!selected.contains({placement, name}), pointer + ": duplicate parameter");
        if (placement == "path")
            require(required && pathVariables.erase(name) == 1, pointer + ": path parameter must match the template and be required");
        const auto argument = member(parameter, "argument", pointer);
        auto type = takeArgument(types, argument, pointer + "/argument");
        if (!required) {
            require(type.starts_with("Optional<") && type.ends_with('>'),
                    pointer + ": an omittable query parameter needs an Optional argument");
            type = type.substr(9, type.size() - 10);
        }
        Json projected = {
            {"name", name}, {"in", placement}, {"required", required},
            {"schema", Schemas::parameter(type, pointer + "/argument")},
        };
        const auto description = Documentation::section(&documentation, "param", argument);
        if (!description.empty())
            projected["description"] = description;
        selected[{placement, name}] = std::move(projected);
    }
    require(pathVariables.empty(), location + ": missing parameter for path template");
    for (auto& [_, parameter] : selected)
        operation["parameters"].push_back(std::move(parameter));
}

Json responses(const Json& route, const std::string& returnType, const std::string& verb,
               const Json& methodDocs, const Documentation& docs, Schemas& schemas, const std::string& location) {
    const auto success = member(route, "successStatus", location);
    const auto& authored = route.at("responses");
    const auto pointer = location + "/responses";
    require(success.size() == 3 && success.front() == '2' && authored.is_object() &&
                authored.size() <= 32 && authored.contains(success),
            pointer + ": expected an explicit 2xx success response among up to 32 statuses");
    Json output = Json::object();
    for (auto item = authored.begin(); item != authored.end(); ++item) {
        const auto& status = item.key();
        const auto at = pointer + "/" + status;
        require(status.size() == 3 && status.front() >= '2' && status.front() <= '5' &&
                    status.find_first_not_of("0123456789") == std::string::npos,
                pointer + ": unsupported HTTP response status");
        const auto& value = item.value();
        tools::exactObject(value, {}, {"mediaType", "type"}, at);
        const bool typed = value.contains("type");
        require(typed == value.contains("mediaType"), at + ": body requires both type and mediaType");
        Json response{{"description", "HTTP " + status}};
        std::string description;
        if (status == success)
            description = Documentation::section(&methodDocs, "returns");
        if (typed) {
            require(verb != "head" && status != "204" && status != "205" && status != "304",
                    at + ": this response cannot carry a body");
            const auto type = member(value, "type", at);
            require(status != success || type == returnType, at + ": success schema differs from the checked return type");
            response["content"] = content(value, type, schemas, at, "type");
            if (description.empty())
                description = Documentation::section(docs.find(type), "summary");
        } else {
            require(status != success || returnType == "void", at + ": checked return type requires a success body");
        }
        if (!description.empty())
            response["description"] = std::move(description);
        output[status] = std::move(response);
    }
    return output;
}

}

Json exportDocument(const Json& contract, const Json& model, const Documentation& docs) {
    require(model.at("protocol") == "pipelang.native-model-manifest.v2", ": unsupported checked model manifest");
    tools::exactObject(contract, {"protocol", "service", "json", "routes"}, {}, "/");
    require(contract.at("protocol") == "pipelang.openapi-contract.v1", "/protocol: unsupported route contract");
    const auto& json = contract.at("json");
    tools::exactObject(json, {"propertyNames", "optionalValues", "unknownProperties"}, {}, "/json");
    require(json.at("propertyNames") == "identity", "/json/propertyNames: unsupported JSON naming policy");
    require(json.at("optionalValues") == "null", "/json/optionalValues: unsupported optional JSON encoding");
    require(json.at("unknownProperties") == "reject", "/json/unknownProperties: unsupported JSON property admission");
    const auto& service = contract.at("service");
    tools::exactObject(service, {"symbol", "title", "version"}, {}, "/service");
    const auto symbol = member(service, "symbol", "/service");
    const auto& checked = owner(model, symbol);
    const auto* serviceDocs = docs.find(symbol);
    require(serviceDocs != nullptr, "/service/symbol: selected service is missing from the checked documentation graph");
    const auto& routes = contract.at("routes");
    require(routes.is_array() && !routes.empty() && routes.size() <= 128, "/routes: expected 1–128 selected routes");

    Schemas schemas(model, docs);
    Json paths = Json::object();
    std::map<std::string, std::pair<std::string, std::string>> shapes;
    std::map<std::pair<std::string, std::string>, std::string> endpoints;
    std::map<std::string, std::string> operations;
    bool mutualTls = false;
    for (std::size_t index = 0; index < routes.size(); ++index) {
        const auto& route = routes[index];
        const auto location = "/routes/" + std::to_string(index);
        tools::exactObject(route, {"handler", "method", "path", "security", "parameters", "successStatus", "responses"},
                           {"body"}, location);
        const auto name = member(route, "handler", location);
        const auto path = member(route, "path", location);
        const auto verb = member(route, "method", location);
        const auto security = member(route, "security", location);
        const auto pattern = parsePath(path, location + "/path");
        static const std::set<std::string> methods{"get", "head", "options", "post", "put", "patch", "delete", "trace"};
        require(methods.contains(verb), location + "/method: unsupported HTTP method");
        require(security == "anonymous" || security == "mutualTLS", location + "/security: unsupported authentication policy");
        const auto [prior, inserted] = shapes.try_emplace(pattern.shape, path, location);
        require(inserted || prior->second.first == path, location + "/path: equivalent template at " + prior->second.second);
        if (inserted) {
            for (const auto& [shape, routeSource] : shapes) {
                require(shape == pattern.shape || !overlaps(shape, pattern.shape),
                        location + "/path: overlapping template at " + routeSource.second);
            }
        }
        const auto [endpoint, available] = endpoints.try_emplace(std::pair{path, verb}, location);
        require(available, location + ": conflicting route " + verb + " " + path + " at " + endpoint->second);
        const auto [previous, unique] = operations.try_emplace(name, location);
        require(unique, location + "/handler: operation already selected at " + previous->second);

        const auto handlerLocation = location + "/handler";
        const auto& method = handler(checked, name, handlerLocation);
        const auto declaringSymbol = method.value("declaringType", symbol);
        const auto& declaringOwner = declaringSymbol == symbol ? checked : owner(model, declaringSymbol);
        const auto& methodDocs = docs.method(declaringSymbol, declaringOwner, method, handlerLocation);
        std::map<std::string, std::string> types;
        for (const auto& parameter : method.at("parameters"))
            types.emplace(parameter.at("name").get<std::string>(), parameter.at("type").get<std::string>());
        Json operation{{"operationId", name}, {"security", Json::array()}};
        const auto summary = Documentation::section(&methodDocs, "summary");
        if (!summary.empty())
            operation["summary"] = summary;
        const auto remarks = Documentation::section(&methodDocs, "remarks");
        if (!remarks.empty())
            operation["description"] = remarks;
        if (security == "mutualTLS") {
            mutualTls = true;
            operation["security"].push_back({{"mutualTLS", Json::array()}});
        }
        addParameters(operation, route, methodDocs, types, pattern.parameters, location + "/parameters");
        if (route.contains("body")) {
            const auto pointer = location + "/body";
            require(verb == "post" || verb == "put" || verb == "patch", pointer + ": unsupported request body method");
            const auto& body = route.at("body");
            tools::exactObject(body, {"argument", "mediaType"}, {}, pointer);
            const auto argument = member(body, "argument", pointer);
            const auto type = takeArgument(types, argument, pointer + "/argument");
            operation["requestBody"] = {{"required", true}, {"content", content(body, type, schemas, pointer, "argument")}};
            const auto description = Documentation::section(&methodDocs, "param", argument);
            if (!description.empty())
                operation["requestBody"]["description"] = description;
        }
        require(types.empty(), location + ": checked handler has unmapped parameters");
        operation["responses"] = responses(route, method.at("returnType").get<std::string>(), verb,
                                           methodDocs, docs, schemas, location);
        const auto example = Documentation::section(&methodDocs, "example");
        addExamples(operation, schemas.components(), example, Documentation::source(methodDocs) + " <example>");
        paths[path][verb] = std::move(operation);
    }

    Json document{
        {"openapi", specificationVersion},
        {"info", {{"title", member(service, "title", "/service")}, {"version", member(service, "version", "/service")}}},
        {"paths", std::move(paths)},
    };
    const auto description = Documentation::section(serviceDocs, "summary");
    if (!description.empty())
        document["info"]["description"] = description;
    if (!schemas.components().empty())
        document["components"]["schemas"] = schemas.components();
    if (mutualTls)
        document["components"]["securitySchemes"]["mutualTLS"] = {{"type", "mutualTLS"}};
    return document;
}

}
