// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CppStaticModelFunction.hpp"
#include "CppContract.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>
#include <vector>
#include <pipelang/model/limits.hpp>

namespace pipelang::models::native_ir {
namespace {
using tools::Json;
using tools::require;

std::string sourceScope(const Declaration& declaration)
{
    std::string result;
    for (const char character : declaration.sourceName)
        result += character == '.' ? "::" : std::string(1, character);
    return contract::qualified(result);
}

class StaticModelFunctionEmitter {
public:
    StaticModelFunctionEmitter(const Program& program, const Declaration& model, const Json& mapping)
        : program_(program), model_(model), mapping_(mapping) {}

    std::string generate()
    {
        tools::exactObject(mapping_, {"protocol", "header", "class", "name", "source", "modelHeader",
            "modelNamespace", "records", "onFailure"}, {"evaluationSteps", "noexcept"}, "C++ static model function");
        require(model_.modelExported && model_.fields.empty() && model_.baseClass.empty()
            && model_.interfaces.empty() && model_.typeParameters.empty() && model_.genericSourceName.empty(),
            "static model function requires a fieldless nongeneric exported model");
        for (const auto& method : model_.methods) {
            if (method.constructor)
                require(method.parameters.empty() && method.body.empty() && method.fieldInitializers.empty(),
                    "static model function cannot bypass an authored constructor");
        }
        const auto source = contract::identifier(mapping_.at("source"));
        const auto matches = [&](const Method& candidate) {
            return candidate.visible && !candidate.constructor && !candidate.staticMethod
                && (candidate.sourceName.empty() ? candidate.name : candidate.sourceName) == source;
        };
        require(std::ranges::count_if(model_.methods, matches) == 1,
            "static model function requires one public operation " + source);
        const auto& method = *std::ranges::find_if(model_.methods, matches);
        require(!method.pure && !method.asynchronous && !method.virtualMethod && method.typeParameters.empty()
            && method.parameters.size() <= 16, "static model function requires a synchronous ordinary bounded-arity operation");
        require(mapping_.at("records").is_object() && mapping_.at("records").size() <= 64,
            "static model function requires bounded record mappings");
        const auto policy = tools::text(mapping_.at("onFailure"), "static model function failure policy", 32);
        require(policy == "throw" || policy == "terminate", "unsupported static model function failure policy");
        bool noException = false;
        if (mapping_.contains("noexcept")) {
            require(mapping_.at("noexcept").is_boolean(), "static model function noexcept must be Boolean");
            noException = mapping_.at("noexcept").get<bool>();
        }
        require(!noException || policy == "terminate", "static model function noexcept requires terminate policy");
        std::size_t steps = pipelang::model::defaultEvaluationSteps;
        if (mapping_.contains("evaluationSteps")) {
            const auto& selected = mapping_.at("evaluationSteps");
            require(selected.is_number_unsigned() || (selected.is_number_integer() && selected.get<std::int64_t>() > 0),
                "static model function evaluationSteps must be positive");
            const auto count = selected.get<std::uint64_t>();
            require(count > 0 && count <= pipelang::model::defaultEvaluationSteps,
                "static model function evaluationSteps must not exceed the default ceiling");
            steps = static_cast<std::size_t>(count);
        }
        nativeClass_ = contract::qualified(mapping_.at("class"));
        const auto name = contract::identifier(mapping_.at("name"));
        modelNamespace_ = contract::qualified(mapping_.at("modelNamespace"));
        helper_ = "pipelang_static_model_" + tools::sha256(nativeClass_ + "::" + name + ";" + model_.sourceName);
        const auto modelType = "::" + modelNamespace_ + "::source::" + sourceScope(model_);
        validateShape(method.result, false, 0);
        for (const auto& parameter : method.parameters)
            validateShape(parameter.type, true, 0);
        out_ << "// Generated from a checked PipeLang static model operation.\n#include <"
             << contract::headerPath(mapping_.at("header")) << ">\n#include <"
             << contract::headerPath(mapping_.at("modelHeader")) << ">\n"
             << "#include <cstddef>\n#include <cstdint>\n#include <exception>\n#include <type_traits>\n\nnamespace "
             << helper_ << " {\n";
        prepare(method.result);
        for (const auto& parameter : method.parameters)
            prepare(parameter.type);
        require(used_.size() == mapping_.at("records").size(), "static model function has unused record mappings");
        out_ << "}\n\n" << nativeType(method.result) << " " << nativeClass_ << "::" << name << "(";
        for (std::size_t index = 0; index < method.parameters.size(); ++index) {
            if (index)
                out_ << ", ";
            out_ << parameterType(method.parameters[index].type) << " input" << index;
        }
        out_ << ")" << (noException ? " noexcept" : "") << "\n{\n"
             << "    using Signature = " << nativeType(method.result) << " (*)(";
        for (std::size_t index = 0; index < method.parameters.size(); ++index) {
            if (index)
                out_ << ", ";
            out_ << parameterType(method.parameters[index].type);
        }
        out_ << ")" << (noException ? " noexcept" : "") << ";\n"
             << "    static_assert(std::is_same_v<decltype(&" << nativeClass_ << "::" << name << "), Signature>);\n";
        const auto indent = policy == "terminate" ? "        " : "    ";
        if (policy == "terminate")
            out_ << "    try {\n";
        for (std::size_t index = 0; index < method.parameters.size(); ++index) {
            out_ << indent << "const auto argument" << index << " = "
                 << convert(method.parameters[index].type, "input" + std::to_string(index), true) << ";\n";
        }
        out_ << indent << "pipelang::model::TaskOptions options;\n"
             << indent << "options.evaluationStepsPerSegment = " << steps << ";\n"
             << indent << modelType << " model(options);\n"
             << indent << "const auto reply = model." << contract::identifier(method.name) << "(";
        for (std::size_t index = 0; index < method.parameters.size(); ++index) {
            if (index)
                out_ << ", ";
            out_ << "argument" << index;
        }
        out_ << ");\n" << indent << "static_assert(sizeof(model) + sizeof(reply)";
        for (std::size_t index = 0; index < method.parameters.size(); ++index)
            out_ << " + sizeof(input" << index << ") + sizeof(argument" << index << ")";
        out_ << " + sizeof(" << nativeType(method.result) << ")";
        for (const auto& record : conversionFrames_)
            out_ << " + 2 * (sizeof(" << record.first << ") + sizeof(" << record.second << "))";
        out_ << " + 256 <= 65536, \"static model function exceeds 64 KiB frame ceiling\");\n"
             << indent << "if (!reply.is_success())\n"
             << indent << "    throw pipelang::model::ExecutionFailure(reply.error());\n"
             << indent << "return " << convert(method.result, "reply.value()", false) << ";\n";
        if (policy == "terminate")
            out_ << "    } catch (...) {\n        std::terminate();\n    }\n";
        out_ << "}\n";
        auto result = out_.str();
        require(result.size() <= (4U << 20), "static model function projection exceeds 4 MiB");
        return result;
    }

private:
    const Declaration* declaration(const Type& type) const
    {
        const auto found = std::ranges::find(program_.declarations, type.name, &Declaration::name);
        return found == program_.declarations.end() ? nullptr : std::addressof(*found);
    }

    bool isRecord(const Type& type) const
    {
        const auto* value = declaration(type);
        return value && value->kind == "Record";
    }

    std::string nativeType(const Type& type) const
    {
        require(type.arguments.empty(), "static model function values require closed scalar/record shape");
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
        if (type.name == "CancellationToken")
            return "pipelang::model::CancellationToken";
        const auto* record = declaration(type);
        require(record && record->kind == "Record", "static model function values cannot escape objects, handles or dynamic storage");
        require(mapping_.at("records").contains(record->sourceName), "static model function is missing record " + record->sourceName);
        return "::" + contract::qualified(mapping_.at("records").at(record->sourceName).at("type"));
    }

    void validateShape(const Type& type, bool tokenAllowed, std::size_t depth)
    {
        require(depth < 16, "static model function record nesting exceeds 16");
        require(type.name != "CancellationToken" || tokenAllowed, "static model function cancellation tokens cannot escape");
        require(slots_ < 4096, "static model function exceeds 4096 logical value slots");
        ++slots_;
        nativeType(type);
        if (!isRecord(type))
            return;
        const auto& record = *declaration(type);
        conversionFrames_.emplace_back(nativeType(type), sourceType(record));
        require(active_.insert(type.name).second, "static model function cannot project recursive records");
        require(record.fields.size() <= 128, "static model function record exceeds 128 fields");
        for (const auto& field : record.fields)
            validateShape(field.type, false, depth + 1);
        active_.erase(type.name);
    }

    std::string parameterType(const Type& type) const
    {
        if (isRecord(type))
            return "const " + nativeType(type) + "&";
        return nativeType(type);
    }

    std::string sourceType(const Declaration& record) const
    {
        return "::" + modelNamespace_ + "::source::" + sourceScope(record);
    }

    std::string convert(const Type& type, const std::string& value, bool toSource) const
    {
        if (!isRecord(type))
            return value;
        return helper_ + (toSource ? "::toSource" : "::toNative")
            + std::to_string(indices_.at(type.name)) + "(" + value + ")";
    }

    void prepare(const Type& type)
    {
        if (!isRecord(type) || indices_.contains(type.name))
            return;
        const auto& record = *declaration(type);
        const auto& binding = mapping_.at("records").at(record.sourceName);
        tools::exactObject(binding, {"type", "fields"}, {}, "static model function record");
        std::set<std::string> fields;
        std::set<std::string> members;
        for (const auto& field : record.fields) {
            fields.insert(field.name);
            prepare(field.type);
        }
        tools::exactObject(binding.at("fields"), fields, {}, "static model function fields");
        for (const auto& field : record.fields)
            require(members.insert(contract::identifier(binding.at("fields").at(field.name))).second,
                "static model function native fields overlap");
        const auto ordinal = indices_.size();
        indices_[type.name] = ordinal;
        used_.insert(record.sourceName);
        for (const bool toSource : {true, false}) {
            const auto returned = toSource ? sourceType(record) : nativeType(type);
            const auto input = toSource ? nativeType(type) : sourceType(record);
            out_ << "[[maybe_unused]] static " << returned << " " << (toSource ? "toSource" : "toNative")
                 << ordinal << "(const " << input << "& value)\n{\n"
                 << "    static_assert(std::is_trivially_copyable_v<" << nativeType(type) << ">);\n"
                 << "    static_assert(std::is_standard_layout_v<" << nativeType(type) << ">);\n"
                 << "    " << returned << " candidate{};\n";
            for (const auto& field : record.fields) {
                const auto member = contract::identifier(binding.at("fields").at(field.name));
                const auto read = toSource ? member : contract::identifier(field.name);
                const auto write = toSource ? contract::identifier(field.name) : member;
                out_ << "    static_assert(std::is_same_v<std::remove_cvref_t<decltype(value." << read << ")>, "
                     << (toSource ? nativeType(field.type) : sourceFieldType(field.type)) << ">);\n"
                     << "    candidate." << write << " = " << convert(field.type, "value." + read, toSource) << ";\n";
            }
            out_ << "    return candidate;\n}\n";
        }
    }

    std::string sourceFieldType(const Type& type) const
    {
        if (isRecord(type))
            return sourceType(*declaration(type));
        return nativeType(type);
    }

    const Program& program_;
    const Declaration& model_;
    const Json& mapping_;
    std::string nativeClass_;
    std::string modelNamespace_;
    std::string helper_;
    std::size_t slots_ = 0;
    std::set<std::string> active_;
    std::set<std::string> used_;
    std::map<std::string, std::size_t> indices_;
    std::vector<std::pair<std::string, std::string>> conversionFrames_;
    std::ostringstream out_;
};
}

std::string emitCppStaticModelFunction(const Program& program, const Declaration& model, const tools::Json& mapping)
{
    return StaticModelFunctionEmitter(program, model, mapping).generate();
}
}
