// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CppServiceModel.hpp"
#include "CppContract.hpp"

#include <algorithm>
#include <sstream>

namespace pipelang::models::native_ir {
namespace {

using contract::identifier;
using contract::qualified;
using contract::quotedMessage;
using tools::Json;
using tools::require;

using service::findType;
using service::lookup;

class ServiceEmitter {
public:
    ServiceEmitter(const Program& program, const std::string& entry, const Json& mapping)
        : program_(program), contract_(mapping), receiver_(findType(program, entry)),
          port_(findType(program, mapping.at("interface").get<std::string>())),
          fault_(findType(program, mapping.at("fault").get<std::string>())),
          name_(identifier(mapping.at("class"))), portName_(qualified(mapping.at("port"))),
          config_(mapping.contains("config") ? qualified(mapping.at("config")) : ""), code_(qualified(mapping.at("code"))),
          symbol_(identifier(mapping.at("symbol"))), records_(mapping.at("records")) {}

    std::string generate()
    {
        tools::exactObject(contract_, {"protocol", "header", "namespace", "class", "symbol",
            "port", "interface", "fault", "code", "result", "status",
            "wrongThread", "reentrant", "nullPort", "records", "methods"},
            {"factory", "dispose", "config", "getter", "callbackProjection", "callbackProjectionError", "error"}, "C++ service");
        require(contract_.contains("callbackProjection") == contract_.contains("callbackProjectionError"),
            "owned callback projection requires its explicit error code");
        if (contract_.contains("callbackProjection"))
            require(contract_.at("callbackProjection") == "nativeStopToken",
                "unknown owned callback projection");
        require(contract_.contains("config") == contract_.contains("getter"),
            "service config and getter must be supplied together");
        require(receiver_.kind == "Class" && port_.kind == "Interface" && !port_.sourceInterface,
            "expected a concrete service with an injected host interface");
        require(std::ranges::any_of(receiver_.methods, [&](const Method& method) {
            return method.constructor && method.visible && method.parameters.size() == (config_.empty() ? 1U : 2U) &&
                method.parameters[0].type.name == port_.name &&
                (config_.empty() || method.parameters[1].type.name == "int");
        }), "service constructor must match the selected port and configuration");
        require(fault_.kind == "Record" && fault_.fields.size() >= 2 &&
            (contract_.contains("error") || fault_.fields.size() == 2) && fault_.fields[0].name == "code" &&
            fault_.fields[1].name == "message" && fault_.fields[1].type.name == "string",
            "expected a typed code and message record");
        const auto& codes = findType(program_, fault_.fields[0].type.name);
        require(codes.kind == "Enum" && !codes.values.empty() && codes.values.back() == "Cancelled",
            "service error enum must end in Cancelled");
        if (contract_.contains("callbackProjectionError")) {
            const auto error = identifier(contract_.at("callbackProjectionError"));
            require(error != "Cancelled" && std::ranges::find(codes.values, error) != codes.values.end(),
                "owned callback projection error must name a declared failure code");
        }
        const auto& methods = contract_.at("methods");
        require(methods.is_array() && !methods.empty() && methods.size() <= 64 &&
            records_.is_array() && records_.size() <= 32, "invalid service mapping size");
        out_ << "// Generated PipeLang service projection.\n#include <" << contract::headerPath(contract_.at("header"))
             << ">\n#include <pipelang/model/hosted_owner.hpp>\n#include <pipelang/model/hosted_session.hpp>\n"
             << "#include <pipelang/model/hosted_callback.hpp>\n"
             << "#include <array>\n#include <bit>\n#include <exception>\n#include <functional>\n#include <optional>\n#include <stdexcept>\n#include <utility>\n"
             << "#include <variant>\n#include <vector>\n\n"
             << "namespace " << qualified(contract_.at("namespace")) << " {\n"
             << "namespace pl = pipelang::native_app_v19;\n"
             << "extern \"C\" const pl::HostedModel " << symbol_ << ";\n";
        if (contract_.contains("factory"))
            out_ << "extern \"C\" const pl::HostedModel " << identifier(contract_.at("factory").at("symbol")) << ";\n";
        out_ << "namespace {\nusing Value = pl::HostedValue;\nusing Outcome = pipelang::model::Outcome;\n";
        for (const auto& record : records_)
            emitRecord(record);
        errors(codes);
        callbacks(methods);
        state();
        bool primary = true;
        std::set<std::string> names;
        for (const auto& binding : methods) {
            require(names.insert(identifier(binding.at("name"))).second, "duplicate service method name");
            operation(binding, primary);
            primary = false;
            require(out_.tellp() <= (4U << 20), "service projection exceeds 4 MiB");
        }
        out_ << "}\n";
        return out_.str();
    }

private:
    std::string typeName(const Type& type) const
    {
        if (type.name == "bool" || type.name == "float32" || type.name == "CancellationToken" ||
            type.name == "int" || type.name == "string" || type.name == "void" || type.name == "uint32" ||
            type.name == "CancellationCallback" || type.name == "CapturedException")
            return type.name;
        if (type.name == "Array" || type.name == "Optional" || type.name == "List")
            return type.name + "<" + typeName(type.arguments.at(0)) + ">";
        return findType(program_, type.name).sourceName;
    }

    bool ownedType(const Type& type) const
    {
        if (type.name == "CancellationCallback" || type.name == "CapturedException")
            return true;
        return (type.name == "Optional" || type.name == "Array" || type.name == "List") &&
            type.arguments.size() == 1 && ownedType(type.arguments.front());
    }

    std::string cpp(const Type& type) const
    {
        if (type.name == "CancellationCallback") {
            require(contract_.value("callbackProjection", "") == "nativeStopToken",
                "owned callbacks require explicit nativeStopToken projection");
            return "std::function<void(std::stop_token)>";
        }
        if (type.name == "CapturedException")
            return "std::exception_ptr";
        if (type.name == "Optional" && ownedType(type)) {
            require(type.arguments.front().name == "CancellationCallback" ||
                type.arguments.front().name == "CapturedException",
                "nullable owned projection requires a callback or captured exception");
            return cpp(type.arguments.front());
        }
        if (type.name == "Array" || (type.name == "List" && ownedType(type)))
            return "std::vector<" + cpp(type.arguments.at(0)) + ">";
        return recordTypes_.at(typeName(type));
    }

    std::string nativeError() const
    {
        if (contract_.contains("error"))
            return qualified(contract_.at("error").at("type"));
        return "Code";
    }

    std::string failureCode(const std::string& code) const
    {
        if (contract_.contains("error"))
            return "makeError(" + code + ")";
        return code;
    }

    std::string readMember(const Json& mapping, const std::string& value) const
    {
        require(mapping.contains("getter") != mapping.contains("member"),
            "expected a getter or a data member");
        if (mapping.contains("getter"))
            return value + "." + identifier(mapping.at("getter")) + "()";
        return value + "." + identifier(mapping.at("member"));
    }

    std::string defaultPredicate(const Type& type,
        const Json& mapping,
        const std::string& value) const
    {
        const auto policy = mapping.at("default").get<std::string>();
        if (policy == "empty") {
            if (type.name == "List" || type.name == "Array")
                return value + ".size() == 0";
            if (type.name == "string")
                return value + ".text().empty()";
        }
        if (policy == "none" && type.name == "Optional")
            return "!" + value + ".hasValue()";
        if (policy == "false" && type.name == "bool")
            return "!" + value + ".boolean()";
        if (policy == "zero") {
            if (type.name == "int")
                return value + ".integer() == 0";
            if (type.name == "uint32")
                return value + ".uint32() == 0";
            if (type.name == "float32")
                return "std::bit_cast<std::uint32_t>(" + value + ".float32()) == 0";
        }
        throw std::runtime_error("aggregate error default does not match its field type");
    }

    void errors(const Declaration& codes)
    {
        out_ << "using Code = " << code_ << ";\n"
             << "Value encodeCode(std::optional<Code> code)\n{\n"
             << "    std::int64_t index = " << codes.values.size() - 1 << ";\n"
             << "    std::string member = \"Cancelled\";\n"
             << "    if (code) {\n        switch (*code) {\n";
        for (std::size_t i = 0; i + 1 < codes.values.size(); ++i) {
            const auto value = identifier(codes.values[i]);
            out_ << "        case Code::" << value << ":\n            index = " << i
                 << ";\n            member = \"" << value << "\";\n            break;\n";
        }
        out_ << "        default:\n            throw std::logic_error(\"unknown service error\");\n"
             << "        }\n    }\n    return Value::fromEnum(" << Json(codes.sourceName).dump()
             << ", index, member);\n}\n\n"
             << "Code decodeCode(const Value& value)\n{\n";
        for (std::size_t i = 0; i + 1 < codes.values.size(); ++i) {
            const auto value = identifier(codes.values[i]);
            out_ << "    if (value.enumerator() == \"" << value << "\")\n        return Code::" << value << ";\n";
        }
        out_ << "    throw std::logic_error(\"unexpected service error\");\n}\n\n";

        if (!contract_.contains("error")) {
            out_ << "Value encodeError(std::optional<Code> code, const std::string& message)\n{\n"
                 << "    return Value::fromRecord(" << Json(fault_.sourceName).dump()
                 << ", {{\"code\", encodeCode(code)}, {\"message\", Value::fromText(message)}});\n}\n\n"
                 << "Code decodeError(const Value& error)\n{\n    return decodeCode(error.field(\"code\"));\n}\n\n";
            return;
        }

        const auto& mapping = contract_.at("error");
        tools::exactObject(mapping, {"type", "code", "fields"}, {}, "aggregate service error");
        const auto errorType = nativeError();
        const auto& code = mapping.at("code");
        tools::exactObject(code, {}, {"getter", "member"}, "aggregate service error code");
        const auto codeRead = readMember(code, "(*error)");
        const auto& fields = mapping.at("fields");
        require(fields.is_object() && fields.size() == fault_.fields.size() - 2,
            "incomplete aggregate service error fields");

        std::string defaults;
        std::string decoded;
        std::string validations;
        std::string encoded;
        for (std::size_t index = 2; index < fault_.fields.size(); ++index) {
            const auto& field = fault_.fields[index];
            const auto key = identifier(field.name);
            require(fields.contains(key), "incomplete aggregate service error fields");
            const auto& item = fields.at(key);
            tools::exactObject(item, {"default"}, {"getter", "member", "integerType"}, "aggregate service error field");
            const auto read = readMember(item, "(*error)");
            const auto input = "error.field(\"" + key + "\")";
            const auto projection = projectField(field.type, item, read, input);
            const auto empty = projection.target + "{}";
            const auto fallback = projectField(field.type, item, empty, input).encoded;
            const auto predicate = defaultPredicate(field.type, item, input);
            defaults += ", " + empty;
            decoded += ", " + projection.decoded;
            validations += "    if (!(" + predicate + "))\n"
                "        throw pipelang::model::ExecutionFailure(\"cancelled service error has a nondefault aggregate payload\");\n";
            encoded += "    fields.emplace_back(\"" + key + "\", error ? " + projection.encoded + " : " + fallback + ");\n";
        }

        // Give each staged field an explicit owner before encoding the next one.
        // Later projection failures must release earlier captured capabilities.
        out_ << errorType << " makeError(Code code)\n{\n    return " << errorType << "(code" << defaults << ");\n}\n\n"
             << "Value encodeError(const " << errorType << "* error, const std::string& message)\n{\n"
             << "    const auto code = error ? std::optional<Code>(" << codeRead << ") : std::nullopt;\n"
             << "    std::vector<std::pair<std::string, Value>> fields;\n"
             << "    fields.reserve(" << fault_.fields.size() << ");\n"
             << "    fields.emplace_back(\"code\", encodeCode(code));\n"
             << "    fields.emplace_back(\"message\", Value::fromText(message));\n" << encoded
             << "    return Value::fromRecord(" << Json(fault_.sourceName).dump() << ", std::move(fields));\n}\n\n"
             << errorType << " decodeError(const Value& error)\n{\n    return " << errorType
             << "(decodeCode(error.field(\"code\"))" << decoded << ");\n}\n\n"
             << "void requireCancelledError(const Value& error)\n{\n" << validations << "}\n\n";
    }

    std::string wrap(const Json& mapping, const std::string& value) const
    {
        if (!mapping.contains("factory"))
            return value;
        return qualified(mapping.at("factory")) + "(" + value + ").value()";
    }

    struct FieldProjection {
        std::string target;
        std::string encoded;
        std::string decoded;
    };

    FieldProjection projectField(const Type& type,
        const Json& item,
        const std::string& read,
        const std::string& input) const
    {
        if (ownedType(type)) {
            const auto target = cpp(type);
            if (type.name == "CancellationCallback")
                return {target, "pl::hostedCallback(" + read + ")",
                    "pl::hostedNativeCallback(" + input + ")"};
            if (type.name == "CapturedException")
                return {target, "Value::fromException(pipelang::model::CapturedException(" + read + "))",
                    input + ".exception()"};
            if (type.name == "Optional") {
                const auto value = projectField(type.arguments.front(), item, read, input + ".value()");
                return {target, "Value::fromOptional(" + Json(typeName(type)).dump() + ", " + read +
                    " ? " + value.encoded + " : Value{})",
                    input + ".hasValue() ? " + value.decoded + " : " + target + "{}"};
            }
            const auto element = projectField(type.arguments.front(), item, "entry", "entry");
            return {target, "pl::hostedList(" + Json(typeName(type)).dump() + ", " + read +
                ", [](const auto& entry) { return " + element.encoded + "; })",
                "pl::hostedVector<" + element.target + ">(" + input +
                ", [](const Value& entry) { return " + element.decoded + "; })"};
        }
        if (type.name == "List" || type.name == "Array") {
            const auto element = projectField(type.arguments.front(), item, "entry", "entry");
            return {"std::vector<" + element.target + ">",
                "pl::hostedList(" + Json(typeName(type)).dump() + ", " + read +
                    ", [](const auto& entry) { return " + element.encoded + "; })",
                "pl::hostedVector<" + element.target + ">(" + input +
                    ", [](const Value& entry) { return " + element.decoded + "; })"};
        }
        if (type.name == "Optional") {
            const auto element = projectField(type.arguments.front(), item, "(*" + read + ")", input + ".value()");
            const auto target = "std::optional<" + element.target + ">";
            return {target, "Value::fromOptional(" + Json(typeName(type)).dump() + ", " + read +
                " ? " + element.encoded + " : Value{})",
                input + ".hasValue() ? " + target + "(" + element.decoded + ") : " + target + "{}"};
        }
        if (type.name == "int") {
            const auto integer = qualified(item.value("integerType", "std::int32_t"));
            return {integer, "Value::fromInteger(" + read + ")",
                wrap(item, "pl::hostedInteger<" + integer + ">(" + input + ")")};
        }
        if (type.name == "bool")
            return {"bool", "Value::fromBoolean(" + read + ")", input + ".boolean()"};
        if (type.name == "string")
            return {"std::string", "Value::fromText(" + read + ")", "std::string(" + input + ".text())"};
        if (type.name == "uint32")
            return {"std::uint32_t", "Value::fromUInt32(" + read + ")", input + ".uint32()"};
        if (type.name == "float32")
            return {"float", "Value::fromFloat32(" + read + ")", input + ".float32()"};
        require(type.arguments.empty(), "unsupported service record member");
        const auto& record = findType(program_, type.name);
        const auto mapped = recordTypes_.find(record.sourceName);
        require(mapped != recordTypes_.end(), "nested service record requires an earlier mapping");
        return {mapped->second, "encode(" + read + ")",
            "decode(" + input + ", static_cast<" + mapped->second + "*>(nullptr))"};
    }

    void emitRecord(const Json& mapping)
    {
        tools::exactObject(mapping, {"source", "type", "fields"}, {"present", "absent", "factory"}, "service record");
        const auto& record = findType(program_, mapping.at("source").get<std::string>());
        const auto name = qualified(mapping.at("type"));
        const auto& fields = mapping.at("fields");
        require(record.kind == "Record" && fields.is_object() && record.fields.size() == fields.size(),
            "incomplete service record");
        std::ostringstream decoded;
        require(!mapping.contains("factory") || !mapping.contains("present"), "ambiguous record factory");
        auto start = name;
        if (mapping.contains("present"))
            start = qualified(mapping.at("present"));
        if (mapping.contains("factory"))
            start = qualified(mapping.at("factory"));
        decoded << "[[maybe_unused]] " << name << " decode(const Value& value, " << name << "*)\n{\n";
        std::string arguments;
        out_ << "[[maybe_unused]] Value encode(const " << name << "& value)\n{\n";
        for (const auto& field : record.fields) {
            const auto key = identifier(field.name);
            const auto& item = fields.at(key);
            tools::exactObject(item, {}, {"getter", "member", "factory", "unwrap", "element", "count",
                "index", "integerType"}, "service field");
            require(item.contains("getter") != item.contains("member"), "expected a getter or a data member");
            const auto getter = item.contains("getter") ? "value." + identifier(item.at("getter")) + "()" :
                "value." + identifier(item.at("member"));
            const auto input = "value.field(\"" + key + "\")";
            const auto local = "field_" + key;
            auto read = getter;
            if (item.contains("unwrap"))
                read += "." + identifier(item.at("unwrap")) + "()";
            std::string encoded;
            std::string result;
            if (field.type.name == "List") {
                require(!item.contains("factory") && !item.contains("unwrap"),
                    "list fields require direct element mappings");
                const auto element = projectField(field.type.arguments.at(0), item, "entry", "entry");
                encoded = "pl::hostedList(" + Json(typeName(field.type)).dump() + ", " + read +
                    ", [](const auto& entry) { return " + element.encoded + "; })";
                result = "pl::hostedVector<" + element.target + ">(" + input +
                    ", [](const Value& entry) { return " + element.decoded + "; })";
            } else if (field.type.name == "Optional" && !ownedType(field.type)) {
                require(arguments.empty() && mapping.contains("present") && mapping.contains("absent"),
                    "optional service discriminant must be first");
                const auto nested = cpp(field.type.arguments.at(0));
                encoded = "Value::fromOptional(" + Json(typeName(field.type)).dump() + ", " + read +
                    " ? encode(*" + read + ") : Value{})";
                decoded << "    if (!" << input << ".hasValue())\n        return "
                        << qualified(mapping.at("absent")) << "();\n";
                result = "decode(" + input + ".value(), static_cast<" + nested + "*>(nullptr))";
            } else if (field.type.name == "Array" && !ownedType(field.type)) {
                require(field.type.arguments.at(0).name == "int",
                    "unsupported service record member");
                const auto count = item.at("count").get<int>();
                require(count > 0 && count <= 1024, "invalid fixed sequence length");
                const auto element = qualified(item.at("element"));
                const auto index = qualified(item.at("index"));
                out_ << "    std::array<" << element << ", " << count << "> " << local << "{};\n"
                     << "    for (std::size_t i = 0; i < " << local << ".size(); ++i)\n"
                     << "        " << local << "[i] = value." << identifier(item.at("getter"))
                     << "(static_cast<" << index << ">(i));\n";
                encoded = "pl::hostedList(\"Array<int>\", " + local + ", [](auto n) { return Value::fromInteger(n); })";
                result = "pl::hostedArray<" + element + ", " + std::to_string(count) + ">(" + input +
                    ", [](const Value& n) { return pl::hostedInteger<" + element + ">(n); })";
            } else {
                auto projection = projectField(field.type, item, read, input);
                encoded = std::move(projection.encoded);
                result = std::move(projection.decoded);
            }
            out_ << "    const auto encoded_" << key << " = " << encoded << ";\n";
            decoded << "    auto " << local << " = " << result << ";\n";
            if (!arguments.empty())
                arguments += ", ";
            arguments += "std::move(" + local + ")";
        }
        out_ << "    return Value::fromRecord(" << Json(record.sourceName).dump() << ", {\n";
        for (const auto& field : record.fields)
            out_ << "        {\"" << field.name << "\", encoded_" << field.name << "},\n";
        out_ << "    });\n}\n\n";
        decoded << "    return " << start << "(" << arguments << ")";
        if (mapping.contains("present") || mapping.contains("factory"))
            decoded << ".value()";
        decoded << ";\n}\n\n";
        out_ << decoded.str();
        require(recordTypes_.emplace(record.sourceName, name).second, "duplicate service record mapping");
    }

    std::string optionsParameter() const
    {
        return config_.empty() ? "" : config_ + " options, ";
    }

    std::string optionsArgument() const
    {
        return config_.empty() ? "" : "options, ";
    }

    void callbacks(const Json& methods)
    {
        out_ << "class Callback final : public pl::HostedService {\npublic:\n"
             << "    using Reply = pipelang::model::Result<pl::HostedServiceValue>;\n"
             << "    Callback(" << optionsParameter() << "std::unique_ptr<" << portName_ << "> service)\n"
             << "        : " << (config_.empty() ? "" : "config(options), ") << "port(std::move(service))\n    {\n"
             << "        if (!port)\n            throw std::invalid_argument(" << quotedMessage(contract_.at("nullPort"))
             << ");\n    }\n\n"
             << "    std::string_view interfaceName() const noexcept override { return "
             << Json(port_.sourceName).dump() << "; }\n\n"
             << "    Reply invoke(std::string_view signature, std::span<const pl::HostedServiceValue> args) override\n    {\n";
        std::set<std::string> exposed;
        for (const auto& binding : methods) {
            tools::exactObject(binding, {"source", "name"}, {"argument", "callback", "noResult",
                "callbackName", "callbackSource", "resultType"}, "service operation");
            if (!binding.contains("callback"))
                continue;
            const auto source = identifier(binding.contains("callbackSource") ? binding.at("callbackSource") : binding.at("source"));
            const auto& method = lookup(program_, port_, source);
            require(exposed.insert(source).second && method.result.arguments.at(1).name == fault_.name,
                "invalid service callback error or duplicate operation");
            const auto& role = binding.at("callback");
            require(role.is_array() && role.size() == method.parameters.size(), "service callback arity mismatch");
            std::string signature = source + "(";
            std::string arguments;
            std::ostringstream checks;
            for (std::size_t i = 0; i < role.size(); ++i) {
                if (i) {
                    signature += ",";
                    arguments += ", ";
                }
                const auto& parameter = method.parameters.at(i).type;
                const auto& type = parameter.name;
                signature += typeName(parameter);
                if (role[i] == "token") {
                    require(type == "CancellationToken", "expected callback cancellation token");
                    arguments += "stop";
                } else if (role[i] == "value" && type != "int") {
                    require(binding.contains("argument"), "missing callback value mapping");
                    const auto& target = lookup(program_, receiver_, identifier(binding.at("source")));
                    require(!target.parameters.empty() && typeName(target.parameters.front().type) == typeName(parameter),
                        "callback parameter must match the exposed argument");
                    const auto slot = "args[" + std::to_string(i) + "]";
                    if (binding.at("argument").value("borrowed", false)) {
                        arguments += "session->input(std::get<Value>(" + slot + "))";
                    } else if (type == "bool") {
                        arguments += "std::get<bool>(" + slot + ")";
                    } else if (ownedType(parameter)) {
                        arguments += projectField(parameter, Json::object(), "", "std::get<Value>(" + slot + ")").decoded;
                    } else if (typeName(parameter) == "Array<float32>") {
                        checks << "            const auto values = pl::hostedVector<float>(std::get<Value>(" << slot
                               << "),\n                [](const Value& item) { return item.float32(); });\n";
                        arguments += "std::span<const float>(values)";
                    } else {
                        arguments += "decode(std::get<Value>(" + slot + "), static_cast<" + cpp(parameter) + "*>(nullptr))";
                    }
                } else {
                    require(type == "int", "expected integer callback argument");
                    if (role[i] == "config") {
                        require(!config_.empty(), "callback requires a configured service");
                        checks << "            if (std::get<std::int64_t>(args[" << i << "]) != "
                               << "static_cast<std::int64_t>(config." << identifier(contract_.at("getter")) << "()))\n"
                               << "                return Reply::Failure(\"host configuration argument changed\");\n";
                        arguments += "config";
                    } else {
                        require(role[i] == "value" && binding.contains("argument"), "unknown service callback argument");
                        const auto converted = "pl::hostedInteger<std::int32_t>(Value::fromInteger(std::get<std::int64_t>(args[" +
                            std::to_string(i) + "])))";
                        arguments += wrap(binding.at("argument"), converted);
                    }
                }
            }
            const auto& payload = method.result.arguments.at(0);
            const auto result = "Result<" + typeName(payload) + "," + fault_.sourceName + ">";
            out_ << "        if (signature == \"" << signature << ")\" && args.size() == " << role.size() << ") {\n"
                 << "            constexpr auto type = " << Json(result).dump() << ";\n";
            out_ << checks.str();
            const auto callback = identifier(binding.contains("callbackName") ? binding.at("callbackName") : binding.at("name"));
            const auto call = "port->" + callback + "(" + arguments + ")";
            if (binding.value("noResult", false)) {
                require(payload.name == "void", "cannot discard a service value");
                out_ << "            " << call << ";\n"
                     << "            return Reply::Success(Value::fromResult(type, Outcome::Success));\n";
            } else {
                out_ << "            const auto result = " << call << ";\n"
                     << "            if (result.cancelled())\n"
                     << "                return Reply::Success(Value::fromResult(type, Outcome::Cancelled,\n"
                     << "                    encodeError(" << (contract_.contains("error") ? "nullptr" : "std::nullopt") << ", result.message())));\n"
                     << "            if (!result.succeeded())\n"
                     << "                return Reply::Success(Value::fromResult(type, Outcome::Failure,\n"
                     << "                    encodeError(" << (contract_.contains("error") ? "&result.error().value()" : "result.error().value()") << ", result.message())));\n"
                     << "            return Reply::Success(Value::fromResult(type, Outcome::Success";
                if (ownedType(payload)) {
                    out_ << ",\n                " << projectField(payload, Json::object(), "result.value()", "").encoded;
                } else if (payload.name == "Array") {
                    out_ << ",\n                pl::hostedList(" << Json(typeName(payload)).dump()
                         << ", result.value(), [](const auto& item) { return encode(item); })";
                } else if (payload.name == "int") {
                    out_ << ", Value::fromInteger(result.value())";
                } else if (payload.name != "void") {
                    out_ << ", encode(result.value())";
                }
                out_ << "));\n";
            }
            out_ << "        }\n";
        }
        require(exposed.size() == port_.methods.size(), "incomplete service callbacks");
        if (contract_.contains("dispose")) {
            const auto cleanup = identifier(contract_.at("dispose"));
            require(std::ranges::any_of(methods, [&](const Json& binding) {
                return binding.value("callbackName", identifier(binding.at("name"))) == cleanup && binding.contains("callback") &&
                    binding.at("callback").empty() && binding.value("noResult", false);
            }), "service disposal requires a parameterless no-result callback");
        }
        out_ << "        return Reply::Failure(\"unmapped host operation\");\n    }\n\n";
        if (!config_.empty())
            out_ << "    const " << config_ << " config;\n";
        out_ << "    std::unique_ptr<" << portName_
             << "> port;\n    std::stop_token stop;\n    pl::HostedSession* session = nullptr;\n};\n}\n\n";
    }

    void state()
    {
        const auto parameter = config_.empty() ? std::string{} : config_ + " options";
        const auto argument = config_.empty() ? "" : "options";
        std::string limit;
        if (!config_.empty())
            limit = "static_cast<std::int64_t>(options." + identifier(contract_.at("getter")) + "())";
        out_ << "namespace {\nstruct ServiceBinding {\n"
             << "    bool active = false;\n    std::shared_ptr<Callback> callback;\n"
             << "    pl::HostedSession session;\n\n"
             << "    ServiceBinding(" << optionsParameter() << "std::unique_ptr<" << portName_ << "> service)\n"
             << "        : callback(std::make_shared<Callback>(" << optionsArgument() << "std::move(service))),\n"
             << "          session(" << symbol_ << ", std::array<pl::HostedConstructorArgument, "
             << (config_.empty() ? 1 : 2) << ">{callback" << (limit.empty() ? "" : ", " + limit) << "}) {}\n";
        if (contract_.contains("factory")) {
            const auto& factory = contract_.at("factory");
            tools::exactObject(factory, {"name", "symbol"}, {}, "native service factory");
            out_ << "\n    explicit ServiceBinding(" << parameter << ")\n"
                 << "        : session(" << identifier(factory.at("symbol"))
                 << ", std::array<pl::HostedConstructorArgument, " << (config_.empty() ? 0 : 1) << ">{" << limit << "}) {}\n";
        }
        if (contract_.contains("dispose")) {
            const auto cleanup = identifier(contract_.at("dispose"));
            out_ << "\n    ~ServiceBinding()\n    {\n"
                 << "        if (callback)\n            callback->port->" << cleanup << "();\n    }\n";
        }
        out_ << "\n    struct Invocation {\n"
             << "        ServiceBinding& state;\n        Invocation(ServiceBinding& target, std::stop_token stop) : state(target)\n"
             << "        {\n            state.active = true;\n"
             << "            if (state.callback) {\n                state.callback->stop = stop;\n"
             << "                state.callback->session = &state.session;\n            }\n        }\n"
             << "        ~Invocation()\n        {\n"
             << "            if (state.callback) {\n                state.callback->stop = {};\n"
             << "                state.callback->session = nullptr;\n            }\n"
             << "            state.active = false;\n        }\n    };\n};\n\n";
        out_ << "}\n\nstruct " << name_ << "::State {\n"
             << "    template<class... Args>\n"
             << "    explicit State(Args&&... args) : binding(std::forward<Args>(args)...) {}\n\n"
             << "    pl::HostedOwner<ServiceBinding> binding;\n};\n\n";
        out_ << name_ << "::" << name_ << "(" << optionsParameter() << "std::unique_ptr<" << portName_
             << "> service)\n    : m_state(std::make_unique<State>(" << optionsArgument() << "std::move(service))) {}\n\n";
        if (contract_.contains("factory")) {
            const auto factory = identifier(contract_.at("factory").at("name"));
            out_ << name_ << "::" << name_ << "(" << parameter << ")\n"
                 << "    : m_state(std::make_unique<State>(" << argument << ")) {}\n\n"
                 << "std::unique_ptr<" << name_ << "> " << factory << "(" << parameter << ")\n{\n"
                 << "    return std::unique_ptr<" << name_ << ">(new " << name_ << "(" << argument << "));\n}\n\n";
        }
        out_ << name_ << "::~" << name_ << "() = default;\n\n";
    }

    std::string inputRecord(const Type& parameter) const
    {
        const auto& record = findType(program_, parameter.name);
        require(record.kind == "Record" && record.fields.size() == 2 &&
            record.fields[0].name == "ticket" && record.fields[0].type.name == "int" &&
            record.fields[1].name == "length" && record.fields[1].type.name == "int",
            "borrowed input requires an integer ticket and length record");
        return record.sourceName;
    }

    void operation(const Json& binding, bool primary)
    {
        const auto source = identifier(binding.at("source"));
        const auto& method = lookup(program_, receiver_, source);
        require(method.result.arguments.at(1).name == fault_.name, "mismatched service fault");
        const auto& payload = method.result.arguments.at(0);
        auto result = qualified(contract_.at("status"));
        require(!binding.contains("resultType") || payload.name == "int", "resultType requires an integer result");
        const auto integer = qualified(binding.value("resultType", "std::int64_t"));
        if (payload.name != "void") {
            const auto projected = payload.name == "int" ? integer : cpp(payload);
            result = qualified(contract_.at("result")) + "<" + projected + ">";
        }
        const auto hasArgument = binding.contains("argument");
        require(method.parameters.size() == (hasArgument ? 2U : 1U) &&
            method.parameters.back().type.name == "CancellationToken", "service operation arity or token mismatch");
        out_ << result << " " << name_ << "::" << identifier(binding.at("name")) << "(";
        std::string args;
        std::string borrowed;
        if (hasArgument) {
            const auto& arg = binding.at("argument");
            tools::exactObject(arg, {"type"}, {"unwrap", "factory", "byReference", "borrowed"}, "service argument");
            const auto& parameter = method.parameters[0].type;
            auto projected = ownedType(parameter) ? cpp(parameter) : qualified(arg.at("type"));
            if (ownedType(parameter))
                require(arg.at("type").get_ref<const std::string&>() == projected && arg.size() == 1,
                    "owned service argument must match its native projection");
            if (arg.value("borrowed", false)) {
                require(projected == "float" && arg.size() == 2, "borrowed input requires an unmodified float span");
                projected = "std::span<const float>";
                borrowed = inputRecord(parameter);
            } else if (ownedType(parameter)) {
                args = projectField(parameter, Json::object(), "input", "").encoded + ", ";
            } else if (parameter.name == "int") {
                args = "static_cast<std::int64_t>(input";
                if (arg.contains("unwrap"))
                    args += "." + identifier(arg.at("unwrap")) + "()";
                args += "), ";
            } else if (parameter.name == "bool") {
                require(projected == "bool", "expected a boolean service argument");
                args = "Value::fromBoolean(input), ";
            } else if (typeName(parameter) == "Array<float32>") {
                require(projected == "float" && !arg.value("byReference", false), "expected a float span");
                projected = "std::span<const float>";
                args = "pl::hostedList(\"Array<float32>\", input, [](float sample) { return Value::fromFloat32(sample); }), ";
            } else {
                require(projected == cpp(parameter), "service argument must match its record");
                args = "encode(input), ";
            }
            if (arg.value("byReference", false))
                projected = "const " + projected + "&";
            out_ << projected << " input, ";
        }
        out_ << "std::stop_token cancellation)\n{\n    using Return = " << result << ";\n"
             << "    auto* binding = m_state->binding.get();\n"
             << "    if (!binding)\n"
             << "        return Return::Failure(" << failureCode("Code::WrongThread") << ", " << quotedMessage(contract_.at("wrongThread")) << ");\n"
             << "    if (binding->active)\n"
             << "        return Return::Failure(" << failureCode("Code::ReentrantCall") << ", " << quotedMessage(contract_.at("reentrant")) << ");\n"
             << "    ServiceBinding::Invocation invocation(*binding, cancellation);\n";
        std::ostringstream body;
        const bool projectedCallbacks = contract_.value("callbackProjection", "") == "nativeStopToken";
        body << "    pl::" << (projectedCallbacks ? "HostedCallbackToken" : "HostedStopToken")
             << " token(cancellation);\n";
        const auto entry = primary ? "" : source;
        if (borrowed.empty()) {
            body << "    const auto reply = binding->session.call(\"" << entry << "\", {"
                 << args << "token.token()});\n";
        } else {
            body << "    const auto reply = binding->session.callWithInput(\"" << entry << "\", "
                 << Json(borrowed).dump() << ", input, token.token());\n";
        }
        body << "    if (reply.outcome() != Outcome::Success) {\n        const auto error = reply.error();\n"
             << "        const std::string message(error.field(\"message\").text());\n";
        if (contract_.contains("error")) {
            body << "        if (reply.outcome() == Outcome::Cancelled) {\n"
                 << "            requireCancelledError(error);\n            return Return::Cancelled(message);\n        }\n";
        } else {
            body << "        if (reply.outcome() == Outcome::Cancelled)\n            return Return::Cancelled(message);\n";
        }
        body << "        return Return::Failure(decodeError(error), message);\n    }\n";
        if (payload.name == "void") {
            body << "    return Return::Success({});\n";
        } else if (payload.name == "int") {
            body << "    return Return::Success(pl::hostedInteger<" << integer << ">(reply.value()));\n";
        } else if (ownedType(payload)) {
            body << "    return Return::Success(" <<
                projectField(payload, Json::object(), "", "reply.value()").decoded << ");\n";
        } else if (payload.name == "Array") {
            const auto element = cpp(payload.arguments.at(0));
            body << "    return Return::Success(pl::hostedVector<" << element << ">(reply.value(),\n"
                 << "        [](const Value& item) { return decode(item, static_cast<" << element << "*>(nullptr)); }));\n";
        } else {
            body << "    return Return::Success(decode(reply.value(), static_cast<" << cpp(payload) << "*>(nullptr)));\n";
        }
        if (projectedCallbacks) {
            out_ << "    try {\n";
            std::istringstream lines(body.str());
            for (std::string line; std::getline(lines, line);)
                out_ << "    " << line << "\n";
            out_ << "    } catch (const pl::HostedCallbackProjectionFailure& error) {\n"
                 << "        return Return::Failure(" << failureCode("Code::" + identifier(contract_.at("callbackProjectionError")))
                 << ", error.what());\n    }\n";
        } else {
            out_ << body.str();
        }
        out_ << "}\n\n";
    }

    const Program& program_;
    const Json& contract_;
    const Declaration& receiver_;
    const Declaration& port_;
    const Declaration& fault_;
    std::string name_;
    std::string portName_;
    std::string config_;
    std::string code_;
    std::string symbol_;
    const Json& records_;
    std::map<std::string, std::string> recordTypes_;
    std::ostringstream out_;
};

}

std::string emitCppService(const Program& program, const std::string& entry, const tools::Json& mapping)
{
    return ServiceEmitter(program, entry, mapping).generate();
}

}

