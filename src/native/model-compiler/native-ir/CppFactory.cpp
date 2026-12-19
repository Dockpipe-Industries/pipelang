// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CppFactory.hpp"
#include "CppContract.hpp"
#include "CppServiceModel.hpp"
#include "../NativeNumericExports.hpp"

#include <algorithm>
#include <sstream>

namespace pipelang::models::native_ir {
namespace {
using contract::identifier;
using contract::qualified;
using tools::Json;
using tools::require;

std::string sourceScope(const Declaration& declaration)
{
    std::string name;
    for (const char character : declaration.sourceName) {
        if (character == '.')
            name += "::";
        else
            name += character;
    }
    return qualified(name);
}

std::string scalarType(const Type& type)
{
    require(type.arguments.empty(), "factory values must be scalars");
    if (type.name == "bool")
        return "bool";
    if (type.name == "int")
        return "std::int64_t";
    if (type.name == "uint32")
        return "std::uint32_t";
    if (type.name == "float32")
        return "float";
    if (type.name == "float")
        return "double";
    throw std::runtime_error("unsupported factory scalar " + type.name);
}

std::string parameterType(const Type& source, const Json& native)
{
    require(native.is_string(), "factory parameter type must be text");
    const auto& name = native.get_ref<const std::string&>();
    if (source.name == "int" && source.arguments.empty()) {
        if (name == "int32")
            return "std::int32_t";
        if (name == "uint32")
            return "std::uint32_t";
    }
    require(name == source.name, "factory parameter cannot narrow or change scalar kind");
    return scalarType(source);
}

struct FactoryArguments {
    std::string declaration;
    std::string invocation;
    std::string prefix;
};

FactoryArguments argumentsFor(const Method& method, const Json& mapping)
{
    if (!mapping.contains("parameters")) {
        require(!method.asynchronous && method.pure && method.parameters.size() == 1,
            "factory requires one scalar parameter and a synchronous pure method");
        return {scalarType(method.parameters.front().type) + " input", "input", {}};
    }

    const auto& parameters = mapping.at("parameters");
    require(!method.asynchronous && method.pure && parameters.is_array() &&
        !parameters.empty() && parameters.size() <= 16 && parameters.size() == method.parameters.size(),
        "factory requires matching bounded scalar parameters and a synchronous pure method");

    FactoryArguments result;
    for (std::size_t index = 0; index < parameters.size(); ++index) {
        const auto& source = method.parameters[index].type;
        const auto native = parameterType(source, parameters.at(index));
        const auto variable = "input" + std::to_string(index);
        if (index != 0) {
            result.declaration += ", ";
            result.invocation += ", ";
        }
        result.declaration += native + " " + variable;
        if (native == scalarType(source))
            result.invocation += variable;
        else
            result.invocation += "static_cast<" + scalarType(source) + ">(" + variable + ")";

        // Earlier arguments are validated context. The source supplies
        // the final constructor value, which may be transformed.
        if (index + 1 < parameters.size())
            result.prefix += variable + ", ";
    }
    return result;
}

std::string diagnostic(const Json& value)
{
    // Empty diagnostics remain valid outcomes, not an implied success.
    if (value.is_string() && value.get_ref<const std::string&>().empty())
        return value.dump();
    return contract::quotedMessage(value);
}
}

std::string emitCppFactory(const Program& program, const Declaration& model, const Json& mapping)
{
    tools::exactObject(mapping, {"protocol", "header", "namespace", "class", "name", "source", "result", "errors"},
        {"parameters", "errorType", "checkedOutput"}, "C++ factory");
    const auto nameSpace = qualified(mapping.at("namespace"));
    const auto valueType = identifier(mapping.at("class"));
    const auto name = identifier(mapping.at("name"));
    const auto source = identifier(mapping.at("source"));
    const auto& method = service::lookup(program, model, source);
    const auto arguments = argumentsFor(method, mapping);
    const auto nativeError = mapping.contains("errorType") ? qualified(mapping.at("errorType")) : std::string{};
    require(method.result.name == "Result" && method.result.arguments.size() == 2,
        "factory requires a typed Result");
    const auto payload = scalarType(method.result.arguments.front());
    std::string checkedOutput;
    if (mapping.contains("checkedOutput")) {
        require(method.result.arguments.front().name == "int",
            "checked factory output requires a signed integer payload");
        const auto& selected = mapping.at("checkedOutput");
        require(selected == "int32" || selected == "uint32",
            "checked factory output must select int32 or uint32");
        checkedOutput = parameterType(method.result.arguments.front(), selected);
    }
    const auto& errorType = method.result.arguments.back();
    const auto found = std::ranges::find(program.declarations, errorType.name, &Declaration::name);
    require(errorType.arguments.empty() && found != program.declarations.end() && found->kind == "Enum"
        && !found->values.empty() && found->values.size() <= 128, "factory requires a bounded enum error");
    const auto& error = *found;
    require(NativeNumericExports::admitsHeader(program, model, method),
        "factory requires a checked caller-host numeric export");
    const std::set<std::string> cases(error.values.begin(), error.values.end());
    tools::exactObject(mapping.at("errors"), cases, {}, "factory errors");
    const auto identity = nameSpace + "::" + valueType + "::" + name + "(" + arguments.declaration + ")->" + payload
        + ";" + model.sourceName + "." + source;
    const auto projection = "pipelang_factory_" + tools::sha256(identity);
    auto numeric = generateNumericHeader(program, projection);
    if (const auto pragma = numeric.find("#pragma once\n"); pragma != std::string::npos)
        numeric.erase(pragma, sizeof("#pragma once\n") - 1);
    const auto sourceError = projection + "::numeric_header::source::" + sourceScope(error);
    const auto sourceCall = projection + "::numeric_header::native_numeric::" + sourceScope(model) + "::" + source;
    const auto reply = qualified(mapping.at("result")) + "<" + valueType + ">";
    std::ostringstream output;
    output << "// Generated by PipeLang. Do not edit.\n"
           << "#include <" << contract::headerPath(mapping.at("header")) << ">\n"
           << "#include <cstdint>\n#include <stdexcept>\n#include <string>\n#include <string_view>\n"
           << "#include <type_traits>\n#include <utility>\n" << numeric
           << "\nnamespace " << nameSpace << " {\n"
           << reply << " " << valueType << "::" << name << "(" << arguments.declaration << ")\n{\n"
           << "    using Reply = " << reply << ";\n"
           << "    const auto outcome = " << sourceCall << "(" << arguments.invocation << ");\n"
           << "    static_assert(std::is_same_v<std::remove_cvref_t<decltype(outcome.value())>, " << payload << ">);\n"
           << "    if (outcome.is_success()) {\n";
    if (!checkedOutput.empty()) {
        output << "        if (!std::in_range<" << checkedOutput << ">(outcome.value()))\n"
               << "            throw std::logic_error(\"factory result violates the selected native range\");\n"
               << "        const auto payload = static_cast<" << checkedOutput << ">(outcome.value());\n";
    } else {
        output << "        const auto payload = outcome.value();\n";
    }
    output << "        return Reply::Success(" << valueType << "{" << arguments.prefix << "payload});\n"
           << "    }\n"
           << "    switch (outcome.error()) {\n";
    for (const auto& value : error.values) {
        const auto code = identifier(value);
        const auto message = diagnostic(mapping.at("errors").at(value));
        output << "        case " << sourceError << "::" << code << ":\n"
               << "            if (outcome.is_cancelled())\n"
               << "                return Reply::Cancelled(std::string(" << message << "));\n"
               << "            return Reply::Failure(";
        if (!nativeError.empty())
            output << nativeError << "::" << code << ", ";
        output << "std::string(" << message << "));\n";
    }
    output << "    }\n"
           << "    throw std::logic_error(\"invalid generated factory error\");\n"
           << "}\n}\n";
    auto emitted = output.str();
    require(emitted.size() <= (4U << 20), "factory projection exceeds 4 MiB");
    return emitted;
}
}
