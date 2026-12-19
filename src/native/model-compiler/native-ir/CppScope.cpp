// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CppServiceModel.hpp"
#include "CppContract.hpp"

#include <set>
#include <sstream>

namespace pipelang::models::native_ir {
namespace {

using contract::identifier;
using contract::qualified;
using contract::quotedMessage;
using tools::Json;
using tools::require;

void checkOperation(const Program& program, const Declaration& receiver,
    const Declaration& fault, const std::string& name)
{
    const auto& method = service::lookup(program, receiver, name);
    require(method.parameters.size() == 1 && method.parameters.front().type.name == "CancellationToken" &&
        method.result.arguments.front().name == "void" && method.result.arguments.back().name == fault.name,
        "scope operation must accept cancellation and return the mapped void result");
}

void emitFacade(std::ostream& out, const Json& mapping, const Json& scope, bool primary)
{
    const auto name = identifier(scope.at("class"));
    const auto state = "detail::" + identifier(mapping.at("state"));
    const auto returned = qualified(mapping.at("result")) + "<std::unique_ptr<" + name + ">>";
    const auto method = primary ? "" : identifier(scope.at("acquire"));
    out << name << "::" << name << "(std::unique_ptr<" << state << "> state)\n"
        << "    : m_state(std::move(state)) {}\n\n"
        << name << "::~" << name << "() = default;\n\n"
        << returned << " " << name << "::" << identifier(scope.at("factory"))
        << "(std::stop_token cancellation)\n{\n"
        << "    using Return = " << returned << ";\n"
        << "    auto state = std::make_unique<" << state << ">();\n"
        << "    const auto status = state->acquire(\"" << method << "\", cancellation);\n"
        << "    if (status.cancelled())\n        return Return::Cancelled(status.message());\n"
        << "    if (!status.succeeded())\n        return Return::Failure(status.error().value(), status.message());\n"
        << "    auto scope = std::unique_ptr<" << name << ">(new " << name << "(std::move(state)));\n"
        << "    if (cancellation.stop_requested())\n        return Return::Cancelled("
        << quotedMessage(scope.at("cancelled")) << ");\n"
        << "    return Return::Success(std::move(scope));\n}\n\n"
        << qualified(mapping.at("status")) << " " << name << "::finish(std::stop_token cancellation)\n{\n"
        << "    return m_state->finish(cancellation);\n}\n\n";
}

}

std::string emitCppScope(const Program& program, const std::string& entry, const Json& mapping)
{
    tools::exactObject(mapping, {"protocol", "namespace", "state", "symbol", "fault", "code",
        "result", "status", "finish", "dispose", "wrongThread", "reentrant", "scopes"}, {}, "C++ scope");
    const auto& receiver = service::findType(program, entry);
    require(receiver.kind == "Class" && std::ranges::any_of(receiver.methods, [](const Method& method) {
        return method.constructor && method.visible && method.parameters.empty();
    }), "scope requires a public parameterless constructor");
    const auto& fault = service::findType(program, mapping.at("fault").get<std::string>());
    require(fault.kind == "Record" && fault.fields.size() == 2 && fault.fields[0].name == "code" &&
        fault.fields[1].name == "message" && fault.fields[1].type.name == "string", "invalid scope fault record");
    const auto& codes = service::findType(program, fault.fields[0].type.name);
    require(codes.kind == "Enum" && !codes.values.empty() && codes.values.back() == "Cancelled" &&
        std::ranges::find(codes.values, "WrongThread") != codes.values.end() &&
        std::ranges::find(codes.values, "ReentrantCall") != codes.values.end(), "invalid scope fault codes");

    const auto finish = identifier(mapping.at("finish"));
    const auto dispose = identifier(mapping.at("dispose"));
    require(finish != dispose, "scope finish and disposal must be distinct");
    checkOperation(program, receiver, fault, finish);
    checkOperation(program, receiver, fault, dispose);
    const auto& scopes = mapping.at("scopes");
    require(scopes.is_array() && !scopes.empty() && scopes.size() <= 62, "invalid scope count");
    std::set<std::string> names;
    std::set<std::string> methods{finish, dispose};
    std::set<std::string> headers;
    for (const auto& scope : scopes) {
        tools::exactObject(scope, {"header", "class", "factory", "acquire", "cancelled"}, {}, "scope factory");
        const auto acquire = identifier(scope.at("acquire"));
        require(names.insert(identifier(scope.at("class"))).second && methods.insert(acquire).second,
            "duplicate scope class or operation");
        checkOperation(program, receiver, fault, acquire);
        headers.insert(contract::headerPath(scope.at("header")));
    }

    const auto symbol = identifier(mapping.at("symbol"));
    const auto state = identifier(mapping.at("state"));
    const auto status = qualified(mapping.at("status"));
    const auto code = qualified(mapping.at("code"));
    std::ostringstream out;
    out << "// Generated PipeLang lifetime projection.\n";
    for (const auto& header : headers)
        out << "#include <" << header << ">\n";
    out << "#include <pipelang/model/hosted_scope.hpp>\n\n"
        << "namespace " << qualified(mapping.at("namespace")) << " {\n"
        << "namespace pl = pipelang::native_app_v19;\n"
        << "extern \"C\" const pl::HostedModel " << symbol << ";\n\n"
        << "namespace detail {\nclass " << state << " final : public pl::HostedScope<" << status << ", " << code << "> {\n"
        << "public:\n    " << state << "()\n"
        << "        : HostedScope(" << symbol << ", decode, \"" << finish << "\", \"" << dispose << "\",\n"
        << "            " << quotedMessage(mapping.at("wrongThread")) << ", " << quotedMessage(mapping.at("reentrant"))
        << ") {}\n\nprivate:\n"
        << "    static " << status << " decode(const pl::HostedValue& value)\n    {\n"
        << "        using Outcome = pipelang::model::Outcome;\n"
        << "        if (value.outcome() == Outcome::Success)\n            return " << status << "::Success({});\n"
        << "        const auto error = value.error();\n"
        << "        const std::string message(error.field(\"message\").text());\n"
        << "        if (value.outcome() == Outcome::Cancelled)\n            return " << status << "::Cancelled(message);\n"
        << "        const auto reason = error.field(\"code\");\n";
    for (std::size_t i = 0; i + 1 < codes.values.size(); ++i) {
        const auto member = identifier(codes.values[i]);
        out << "        if (reason.enumerator() == \"" << member << "\")\n"
            << "            return " << status << "::Failure(" << code << "::" << member << ", message);\n";
    }
    out << "        throw std::logic_error(\"unexpected scope error\");\n    }\n};\n}\n\n";
    bool primary = true;
    for (const auto& scope : scopes) {
        emitFacade(out, mapping, scope, primary);
        primary = false;
    }
    out << "}\n";
    return out.str();
}

}
