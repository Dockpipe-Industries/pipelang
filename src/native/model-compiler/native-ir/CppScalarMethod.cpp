// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../InlineIntegerHeader.hpp"
#include "CppScalarMethod.hpp"
#include "CppContract.hpp"
#include "../NativeNumericExports.hpp"

#include <algorithm>
#include <sstream>

namespace pipelang::models::native_ir {
namespace {
using tools::Json;
using tools::require;

std::string sourceScope(const Declaration& declaration)
{
    std::string result;
    for (const char character : declaration.sourceName) {
        if (character == '.')
            result += "::";
        else
            result += character;
    }
    return contract::qualified(result);
}

class ScalarMethodEmitter {
public:
    ScalarMethodEmitter(const Program& program, const Declaration& model, const Json& mapping)
        : program_(program), model_(model), mapping_(mapping) {}

    std::string generate()
    {
        tools::exactObject(mapping_, {"protocol", "header", "class", "name", "source", "const", "records"},
            {"inline", "enumParameters", "byValue", "context", "falseDiagnostic", "noexcept", "returnIntegerType", "returnOptionalEnum", "onFailure"}, "C++ scalar method");
        require(mapping_.at("const").is_boolean(), "scalar method const must be Boolean");
        require(mapping_.at("records").is_object() && mapping_.at("records").size() <= 64,
            "scalar method requires bounded record mappings");
        const auto nativeClass = contract::qualified(mapping_.at("class"));
        const auto name = contract::identifier(mapping_.at("name"));
        const auto source = contract::identifier(mapping_.at("source"));
        const auto matches = [&](const Method& candidate) {
            return candidate.visible && !candidate.constructor
                && (candidate.sourceName.empty() ? candidate.name : candidate.sourceName) == source;
        };
        require(std::ranges::count_if(model_.methods, matches) == 1,
            "expected one public scalar source method " + source);
        const auto& method = *std::ranges::find_if(model_.methods, matches);
        require(!method.asynchronous && method.pure && method.parameters.size() <= 16,
            "scalar method requires a synchronous pure bounded-arity method");
        const bool inlineMethod = mapping_.value("inline", false);
        if (inlineMethod) {
            require(mapping_.at("records").empty() && !mapping_.contains("falseDiagnostic") &&
                inlineType(method.result) && std::ranges::all_of(method.parameters, [](const auto& parameter) {
                    return inlineType(parameter.type);
                }), "inline scalar methods require only integer and Boolean values");
        }
        const bool result = method.result.name == "Result" && method.result.arguments.size() == 2;
        const auto& payload = result ? method.result.arguments.front() : method.result;
        if (result) {
            const auto error = std::ranges::find(program_.declarations, method.result.arguments.back().name, &Declaration::name);
            require(error != program_.declarations.end() && error->kind == "Enum",
                "scalar method Result requires a closed enum error");
        }
        const bool optionalEnum = mapping_.contains("returnOptionalEnum");
        std::string returned;
        if (optionalEnum) {
            require(!result && payload.name == "Optional" && payload.arguments.size() == 1 &&
                payload.arguments.front().name == "int", "optional enum requires Source int?");
            const auto& conversion = mapping_.at("returnOptionalEnum");
            tools::exactObject(conversion, {"type", "members"}, {}, "scalar optional enum");
            returned = "std::optional<::" + contract::qualified(conversion.at("type")) + ">";
        } else {
            returned = scalar(payload);
        }
        const bool checkedReturn = mapping_.contains("returnIntegerType");
        if (checkedReturn) {
            require(payload.name == "int", "scalar method checked integer output requires Source int");
            returned = integerType(mapping_.at("returnIntegerType"));
        }
        if (result || checkedReturn || optionalEnum)
            require(mapping_.contains("onFailure"), "scalar method requires explicit failure policy");
        if (mapping_.contains("onFailure"))
            require(mapping_.at("onFailure") == "terminate", "unsupported scalar method failure policy");
        bool noException = false;
        if (mapping_.contains("noexcept")) {
            require(mapping_.at("noexcept").is_boolean(), "scalar method noexcept must be Boolean");
            noException = mapping_.at("noexcept").get<bool>();
        }
        std::string diagnostic;
        if (mapping_.contains("falseDiagnostic")) {
            require(!result && payload.name == "bool", "diagnostic requires a plain Boolean method");
            require(!noException, "diagnostic cannot write a string in a noexcept method");
            diagnostic = contract::quotedMessage(mapping_.at("falseDiagnostic"));
        }
        NativeNumericExports::Projection selection;
        require(NativeNumericExports::admitsHeader(program_, model_, method, true, &selection),
            "scalar method requires a checked caller-host numeric export");
        std::map<std::size_t, const Json*> contexts;
        if (mapping_.contains("context")) {
            const auto& bindings = mapping_.at("context");
            require(bindings.is_array() && !bindings.empty() && bindings.size() <= 16,
                "scalar method context must be a bounded binding list");
            for (const auto& binding : bindings) {
                tools::exactObject(binding, {"parameter", "member"}, {"integerType", "enumType", "unsignedWord"}, "scalar method context");
                const auto parameter = contract::identifier(binding.at("parameter"));
                contract::memberPath(binding.at("member"));
                std::optional<std::size_t> selected;
                for (std::size_t index = 0; index < method.parameters.size(); ++index) {
                    if (method.parameters[index].name == parameter)
                        selected = index;
                }
                require(selected.has_value(), "scalar method context parameter was not found");
                require(contexts.emplace(*selected, std::addressof(binding)).second,
                    "scalar method context parameter is duplicated");
                if (binding.contains("unsignedWord")) {
                    require(!binding.contains("integerType") && !binding.contains("enumType") &&
                        method.parameters[*selected].type.name == "uint32",
                        "unsigned word context requires Source uint32 and no other conversion");
                    const auto& word = binding.at("unsignedWord");
                    require(word == "low32" || word == "high32" || word == "byte",
                        "unsupported unsigned context word");
                }
                if (binding.contains("enumType")) {
                    require(!binding.contains("integerType") && method.parameters[*selected].type.name == "int",
                        "enum context requires Source int and no integerType");
                    contract::qualified(binding.at("enumType"));
                }
                if (binding.contains("integerType")) {
                    require(method.parameters[*selected].type.name == "int",
                        "scalar method integer context requires Source int");
                    integerType(binding.at("integerType"));
                }
            }
        }
        std::map<std::size_t, std::string> enums;
        if (mapping_.contains("enumParameters")) {
            const auto& parameters = mapping_.at("enumParameters");
            require(parameters.is_object() && !parameters.empty() && parameters.size() <= 16,
                "enumParameters requires a bounded parameter mapping");
            for (std::size_t index = 0; index < method.parameters.size(); ++index) {
                const auto& parameter = method.parameters[index];
                if (!parameters.contains(parameter.name))
                    continue;
                require(!contexts.contains(index) && parameter.type.name == "int",
                    "enum parameter requires a public Source int");
                enums.emplace(index, "::" + contract::qualified(parameters.at(parameter.name)));
            }
            require(enums.size() == parameters.size(), "unknown scalar enum parameter");
        }
        std::set<std::size_t> byValue;
        if (mapping_.contains("byValue")) {
            const auto& names = mapping_.at("byValue");
            require(names.is_array() && !names.empty() && names.size() <= 16,
                "scalar method byValue requires a bounded parameter list");
            for (const auto& item : names) {
                const auto parameter = contract::identifier(item);
                const auto found = std::ranges::find_if(method.parameters, [&](const auto& candidate) {
                    return candidate.name == parameter;
                });
                const auto index = static_cast<std::size_t>(found - method.parameters.begin());
                require(found != method.parameters.end() && !contexts.contains(index) && isRecord(found->type),
                    "scalar method byValue requires a public record parameter");
                require(byValue.insert(index).second, "scalar method byValue parameter is duplicated");
            }
        }
        prefix_ = "pipelang_scalar_" + tools::sha256(nativeClass + "::" + name + ";" + model_.sourceName + "." + source);
        auto numeric = inlineMethod ? generateInlineIntegerHeader(program_, prefix_, selection) :
            generateNumericHeader(program_, prefix_);
        if (const auto pragma = numeric.find("#pragma once\n"); pragma != std::string::npos)
            numeric.erase(pragma, sizeof("#pragma once\n") - 1);
        if (inlineMethod)
            out_ << "#pragma once\n";
        out_ << "// Generated by PipeLang. Do not edit.\n"
             << "#include <" << contract::headerPath(mapping_.at("header")) << ">\n"
             << "#include <cstdint>\n#include <exception>\n#include <optional>\n#include <limits>\n#include <string>\n#include <type_traits>\n" << numeric << "\nnamespace {\n";
        for (const auto& parameter : method.parameters)
            prepare(parameter.type, 0);
        require(indices_.size() == mapping_.at("records").size(), "scalar method has unused record mappings");
        out_ << "}\n\n";
        if (inlineMethod)
            out_ << "inline ";
        out_ << returned << " " << nativeClass << "::" << name << "(";
        bool separated = false;
        for (std::size_t index = 0; index < method.parameters.size(); ++index) {
            if (contexts.contains(index))
                continue;
            if (separated)
                out_ << ", ";
            separated = true;
            const auto& type = method.parameters[index].type;
            const auto native = enums.contains(index) ? enums.at(index) : nativeType(type);
            out_ << (isRecord(type) && !byValue.contains(index) ? "const " + native + "&" : native) << " input" << index;
        }
        if (!diagnostic.empty()) {
            if (separated)
                out_ << ", ";
            out_ << "std::string& diagnostic";
        }
        out_ << ")" << (mapping_.at("const").get<bool>() ? " const" : "")
             << (noException ? " noexcept" : "") << "\n{\n";
        for (const auto& [index, type] : enums) {
            out_ << "    static_assert(std::is_enum_v<" << type << ">);\n"
                 << "    static_assert(std::numeric_limits<std::underlying_type_t<" << type
                 << ">>::digits <= std::numeric_limits<std::int64_t>::digits);\n";
        }
        for (const auto& [index, binding] : contexts) {
            const auto member = contract::memberPath(binding->at("member"));
            auto expected = nativeType(method.parameters[index].type);
            if (binding->contains("unsignedWord"))
                expected = binding->at("unsignedWord") == "byte" ? "std::uint8_t" : "std::uint64_t";
            if (binding->contains("integerType"))
                expected = integerType(binding->at("integerType"));
            if (binding->contains("enumType")) {
                expected = "::" + contract::qualified(binding->at("enumType"));
                out_ << "    static_assert(std::is_enum_v<" << expected << ">);\n"
                     << "    static_assert(std::numeric_limits<std::underlying_type_t<" << expected
                     << ">>::digits <= std::numeric_limits<std::int64_t>::digits);\n";
            }
            out_ << "    static_assert(std::is_same_v<std::remove_cvref_t<decltype(this->" << member
                 << ")>, " << expected << ">);\n";
            if (binding->contains("integerType"))
                out_ << "    static_assert(std::numeric_limits<" << expected
                     << ">::digits <= std::numeric_limits<std::int64_t>::digits);\n";
        }
        out_ << "    const auto computed = " << prefix_ << "::numeric_header::native_numeric::" << sourceScope(model_)
             << "::" << source << "(";
        for (std::size_t index = 0; index < method.parameters.size(); ++index) {
            if (index)
                out_ << ", ";
            std::string argument = "input" + std::to_string(index);
            if (enums.contains(index))
                argument = "static_cast<std::int64_t>(" + argument + ")";
            if (const auto context = contexts.find(index); context != contexts.end()) {
                argument = "this->" + contract::memberPath(context->second->at("member"));
                if (context->second->contains("unsignedWord")) {
                    if (context->second->at("unsignedWord") == "high32")
                        argument += " >> 32";
                    argument = "static_cast<std::uint32_t>(" + argument + ")";
                }
                if (context->second->contains("integerType") || context->second->contains("enumType"))
                    argument = "static_cast<std::int64_t>(" + argument + ")";
            }
            out_ << convert(method.parameters[index].type, argument);
        }
        out_ << ");\n";
        if (result) {
            out_ << "    if (!computed.is_success())\n        std::terminate();\n"
                 << "    const auto value = computed.value();\n";
        } else {
            out_ << "    const auto value = computed;\n";
        }
        if (!diagnostic.empty()) {
            out_ << "    if (value)\n        diagnostic.clear();\n"
                 << "    else\n        diagnostic = " << diagnostic << ";\n";
        }
        if (optionalEnum) {
            emitOptionalEnum(mapping_.at("returnOptionalEnum"));
        } else if (checkedReturn) {
            out_ << "    static_assert(std::numeric_limits<" << returned
                 << ">::digits <= std::numeric_limits<std::int64_t>::digits);\n"
                 << "    if (value < static_cast<std::int64_t>(std::numeric_limits<" << returned << ">::min())\n"
                 << "        || value > static_cast<std::int64_t>(std::numeric_limits<" << returned << ">::max()))\n"
                 << "        std::terminate();\n"
                 << "    return static_cast<" << returned << ">(value);\n";
        } else {
            out_ << "    return value;\n";
        }
        out_ << "}\n";
        auto generated = out_.str();
        require(generated.size() <= (4U << 20), "scalar method projection exceeds 4 MiB");
        return generated;
    }

private:
    static bool inlineType(const Type& type)
    {
        return type.arguments.empty() && (type.name == "int" || type.name == "uint32" || type.name == "bool");
    }

    void emitOptionalEnum(const Json& conversion)
    {
        const auto type = contract::qualified(conversion.at("type"));
        const auto& members = conversion.at("members");
        require(members.is_array() && !members.empty() && members.size() <= 256,
            "optional enum requires one to 256 members");
        out_ << "    static_assert(std::is_enum_v<::" << type << ">);\n"
             << "    if (!value.has_value())\n        return std::nullopt;\n"
             << "    switch (value.value()) {\n";
        std::set<std::string> seen;
        for (std::size_t index = 0; index < members.size(); ++index) {
            const auto name = contract::identifier(members.at(index));
            require(seen.insert(name).second, "duplicate optional enum member");
            out_ << "    case " << index << ":\n        return ::" << type << "::" << name << ";\n";
        }
        out_ << "    default:\n        std::terminate();\n    }\n";
    }

    std::string integerType(const Json& value) const
    {
        require(value.is_string(), "scalar method integerType must be text");
        const auto name = value.get<std::string>();
        require(name == "std::uint32_t" || name == "std::int32_t" || name == "int" || name == "unsigned",
            "unsupported scalar method integerType");
        return name;
    }

    std::string scalar(const Type& type) const
    {
        require(type.arguments.empty(), "scalar method values must have fixed shape");
        if (type.name == "float")
            return "double";
        if (type.name == "float32")
            return "float";
        if (type.name == "int")
            return "std::int64_t";
        if (type.name == "uint32")
            return "std::uint32_t";
        if (type.name == "bool")
            return "bool";
        throw std::runtime_error("unsupported scalar method scalar " + type.name);
    }

    const Declaration* record(const Type& type) const
    {
        const auto found = std::ranges::find(program_.declarations, type.name, &Declaration::name);
        return found != program_.declarations.end() && found->kind == "Record" ? std::addressof(*found) : nullptr;
    }

    bool isRecord(const Type& type) const
    {
        return type.arguments.empty() && record(type);
    }

    std::string nativeType(const Type& type) const
    {
        if (!isRecord(type))
            return scalar(type);
        const auto& declaration = *record(type);
        require(mapping_.at("records").contains(declaration.sourceName),
            "scalar method is missing record " + declaration.sourceName);
        return contract::qualified(mapping_.at("records").at(declaration.sourceName).at("type"));
    }

    std::string convert(const Type& type, const std::string& expression) const
    {
        if (!isRecord(type))
            return expression;
        return prefix_ + "_to_" + std::to_string(indices_.at(type.name)) + "(" + expression + ")";
    }

    void prepare(const Type& type, std::size_t depth)
    {
        nativeType(type);
        if (!isRecord(type) || indices_.contains(type.name))
            return;
        require(depth < 16, "scalar method record nesting exceeds 16");
        const auto& declaration = *record(type);
        const auto& binding = mapping_.at("records").at(declaration.sourceName);
        tools::exactObject(binding, {"type", "fields"}, {}, "scalar method record");
        require(declaration.fields.size() <= 128, "scalar method record exceeds 128 fields");
        std::set<std::string> fields;
        for (const auto& field : declaration.fields) {
            fields.insert(field.name);
            prepare(field.type, depth + 1);
        }
        tools::exactObject(binding.at("fields"), fields, {}, "scalar method fields");
        std::set<std::string> members;
        for (const auto& field : declaration.fields) {
            require(members.insert(contract::identifier(binding.at("fields").at(field.name))).second,
                "scalar method native fields overlap");
        }
        const auto ordinal = indices_.size();
        indices_[type.name] = ordinal;
        const auto sourceType = prefix_ + "::numeric_header::source::" + sourceScope(declaration);
        out_ << "static " << sourceType << " " << prefix_ << "_to_" << ordinal
             << "(const " << nativeType(type) << "& value)\n{\n";
        for (const auto& field : declaration.fields) {
            const auto member = contract::identifier(binding.at("fields").at(field.name));
            out_ << "    static_assert(std::is_same_v<std::remove_cvref_t<decltype(value." << member
                 << ")>, " << nativeType(field.type) << ">);\n";
        }
        out_ << "    return " << sourceType << "{";
        for (std::size_t index = 0; index < declaration.fields.size(); ++index) {
            if (index)
                out_ << ", ";
            const auto& field = declaration.fields[index];
            const auto member = contract::identifier(binding.at("fields").at(field.name));
            out_ << convert(field.type, "value." + member);
        }
        out_ << "};\n}\n";
    }

    const Program& program_;
    const Declaration& model_;
    const Json& mapping_;
    std::string prefix_;
    std::map<std::string, std::size_t> indices_;
    std::ostringstream out_;
};
}

std::string emitCppScalarMethod(const Program& program, const Declaration& model, const tools::Json& mapping)
{
    return ScalarMethodEmitter(program, model, mapping).generate();
}
}
