// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CppJob.hpp"
#include "CppContract.hpp"
#include "CppServiceModel.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace pipelang::models::native_ir {
namespace {
using tools::Json;
using tools::require;
using contract::identifier;
using contract::qualified;

struct Input {
    std::string name;
    std::string kind;
    std::string cpp;
};

class JobEmitter {
public:
    JobEmitter(const Program& program, const std::string& entry, const Json& descriptor)
        : program_(program), descriptor_(descriptor), owner_(service::findType(program, entry)),
          port_(service::findType(program, descriptor.at("interface").get<std::string>())),
          fault_(service::findType(program, descriptor.at("error").at("source").get<std::string>())) {}

    std::string emit()
    {
        tools::exactObject(descriptor_, {"protocol", "header", "namespace", "class", "method", "symbol",
            "interface", "admit", "execute", "rejected", "executor", "result", "status", "arguments",
            "callbacks", "error"}, {"resultType", "exception", "headers", "evaluationSteps", "maximumResultBytes", "byteResult"}, "C++ queued job");
        require(owner_.kind == "Class" && port_.kind == "Interface" && !port_.sourceInterface,
            "queued job requires a concrete owner and a bound host interface");
        require(std::ranges::any_of(owner_.methods, [&](const Method& method) {
            return method.constructor && method.visible && method.parameters.size() == 1 &&
                method.parameters[0].type.name == port_.name;
        }), "queued job constructor must take its input interface");
        const auto& admit = operation("admit", true);
        const auto& execute = operation("execute", true);
        const auto& rejected = operation("rejected", false);
        require(admit.result.arguments[0].name == "void" && rejected.result.arguments[0].name == "void",
            "queued job admission and rejection require void results");
        const auto& payload = execute.result.arguments[0];
        require(payload.name == "void" || payload.name == "int" || payload.name == "bool",
            "queued job completion requires a void, integer or boolean payload");
        byteResult_ = descriptor_.contains("byteResult");
        require(!descriptor_.contains("maximumResultBytes") || byteResult_,
            "queued job maximumResultBytes requires a byte snapshot result");
        if (byteResult_) {
            require(payload.name == "int" && !descriptor_.contains("resultType"),
                "queued byte snapshot requires an integer length without resultType");
            require(descriptor_.contains("maximumResultBytes") &&
                descriptor_.at("maximumResultBytes").is_number_unsigned(),
                "queued byte result requires an unsigned maximumResultBytes profile");
            resultByteLimit_ = descriptor_.at("maximumResultBytes").get<std::uint64_t>();
            require(resultByteLimit_ > 0 && resultByteLimit_ <= 33554432,
                "queued job maximumResultBytes must be between 1 and 33554432");
            validateByteSnapshot();
        }
        require(!descriptor_.contains("resultType") || payload.name == "int",
            "queued job resultType requires an integer payload");
        readInputs();
        const auto result = qualified(descriptor_.at("result"));
        status_ = qualified(descriptor_.at("status"));
        completion_ = status_;
        if (payload.name != "void") {
            std::string type = "bool";
            if (byteResult_)
                type = "std::vector<std::uint8_t>";
            else if (payload.name == "int")
                type = qualified(descriptor_.value("resultType", "std::int64_t"));
            completion_ = result + "<" + type + ">";
        }
        submission_ = result + "<std::future<" + completion_ + ">>";
        out_ << "// Generated PipeLang queued job projection. Do not edit.\n#include <"
             << contract::headerPath(descriptor_.at("header")) << ">\n";
        if (descriptor_.contains("headers")) {
            const auto& headers = descriptor_.at("headers");
            require(headers.is_array() && headers.size() <= 8, "queued job headers exceed the bounded mapping");
            for (const auto& header : headers)
                out_ << "#include <" << contract::headerPath(header) << ">\n";
        }
        out_
             << "#include <pipelang/model/native_host.hpp>\n#include <pipelang/model/hosted_session.hpp>\n"
             << "#include <pipelang/model/queued_job.hpp>\n#include <algorithm>\n#include <array>\n#include <cstddef>\n#include <cstdint>\n"
             << "#include <filesystem>\n#include <future>\n#include <limits>\n#include <memory>\n"
             << "#include <optional>\n#include <span>\n#include <stdexcept>\n#include <string>\n"
             << "#include <utility>\n#include <type_traits>\n#include <vector>\n\nnamespace "
             << qualified(descriptor_.at("namespace")) << " {\nnamespace pl = pipelang::native_app_v19;\n"
             << "namespace model = pipelang::model;\nextern \"C\" const pl::HostedModel "
             << identifier(descriptor_.at("symbol")) << ";\nnamespace {\nusing Value = pl::HostedValue;\n\n";
        emitInput();
        emitFault();
        emitInvoke();
        emitOutcome(admit, "admission", status_);
        if (byteResult_)
            emitByteResult();
        else
            emitOutcome(execute, "completion", completion_);
        emitOutcome(rejected, "rejection", status_);
        out_ << "}\n\n" << submission_ << " " << identifier(descriptor_.at("class")) << "::"
             << identifier(descriptor_.at("method")) << "(" << qualified(descriptor_.at("executor")) << "& executor";
        for (const auto& input : inputs_)
            out_ << ", " << input.cpp << " " << input.name;
        out_ << ", std::stop_token cancellation)\n{\n"
             << "    auto input = std::make_shared<JobInput>(";
        for (std::size_t i = 0; i < inputs_.size(); ++i) {
            if (i)
                out_ << ", ";
            out_ << "std::move(" << inputs_[i].name << ")";
        }
        out_ << ");\n    return pl::submitQueuedJob<" << submission_ << ", " << completion_
             << ">(executor, input, cancellation,\n"
             << "        [](const auto& request, std::stop_token stop) {\n"
             << "            pl::HostedStopToken token(stop);\n"
             << "            return admission(invoke(request, \"" << identifier(descriptor_.at("admit"))
             << "\", {token.token()}));\n        },\n"
             << "        [](const auto& request, std::stop_token stop) {\n"
             << "            pl::HostedStopToken token(stop);\n";
        if (byteResult_) {
            out_ << "            return withInvocation(request, [&](const auto& instance, auto& scope) {\n"
                 << "                const auto result = call(instance, scope, \"" << identifier(descriptor_.at("execute")) << "\", {token.token()});\n"
                 << "                return completion(instance, scope, result);\n            });\n        },\n";
        } else {
            out_ << "            return completion(invoke(request, \"" << identifier(descriptor_.at("execute")) << "\", {token.token()}));\n        },\n";
        }
        out_
             << "        [input](const auto& code, const std::string& message) {\n"
             << "            return rejection(invoke(input, \""
             << identifier(descriptor_.at("rejected"))
             << "\", {std::int64_t(code), Value::fromText(message)}));\n        });\n}\n}\n";
        require(out_.tellp() <= (1U << 20), "queued job projection exceeds 1 MiB");
        return out_.str();
    }

private:
    void validateByteSnapshot()
    {
        const auto& mapping = descriptor_.at("byteResult");
        tools::exactObject(mapping, {"count", "read", "maximumChunks"}, {}, "queued byte snapshot");
        require(mapping.at("maximumChunks").is_number_unsigned(),
            "queued byte snapshot maximumChunks requires an unsigned integer");
        resultChunkLimit_ = mapping.at("maximumChunks").get<std::uint64_t>();
        require(resultChunkLimit_ > 0 && resultChunkLimit_ <= 4096,
            "queued byte snapshot maximumChunks must be between 1 and 4096");
        const auto& count = service::lookup(program_, owner_, identifier(mapping.at("count")));
        const auto& read = service::lookup(program_, owner_, identifier(mapping.at("read")));
        require(count.parameters.empty() && count.result.arguments[0].name == "int" &&
            count.result.arguments[1].name == fault_.name,
            "queued byte snapshot count requires a parameterless integer result");
        require(read.parameters.size() == 1 && read.parameters[0].type.name == "int" &&
            read.result.arguments[0].name == "ByteBuffer" && read.result.arguments[1].name == fault_.name,
            "queued byte snapshot read requires an integer argument and ByteBuffer result");
    }

    const Method& operation(const std::string& field, bool token)
    {
        const auto& method = service::lookup(program_, owner_, identifier(descriptor_.at(field)));
        require(method.result.arguments[1].name == fault_.name, "queued job operations require one error type");
        if (token) {
            require(method.parameters.size() == 1 && method.parameters[0].type.name == "CancellationToken",
                "queued job admission and execution require one cancellation token");
        } else {
            require(method.parameters.size() == 2 && method.parameters[0].type.name == "int" &&
                method.parameters[1].type.name == "string", "queued job rejection requires an integer and message");
        }
        return method;
    }

    void readInputs()
    {
        const auto& arguments = descriptor_.at("arguments");
        require(arguments.is_array() && !arguments.empty() && arguments.size() <= 8,
            "queued job requires one to eight owned inputs");
        std::set<std::string> names;
        for (const auto& argument : arguments) {
            tools::exactObject(argument, {"name", "kind"}, {"type"}, "queued job argument");
            Input input{identifier(argument.at("name")), argument.at("kind").get<std::string>(), {}};
            require(names.insert(input.name).second, "duplicate queued job input");
            require(input.name != "executor" && input.name != "cancellation" && input.name != "input" &&
                input.name != "invoke" && input.name != "interfaceName" && input.name != "JobInput" &&
                input.name != "admission" && input.name != "completion" && input.name != "rejection" &&
                input.name != "withInvocation" && input.name != "call" && input.name != "Value",
                "queued job input collides with projection infrastructure");
            require(!argument.contains("type") || input.kind == "unsigned64",
                "queued job input type requires unsigned64");
            if (input.kind == "bytes")
                input.cpp = "std::vector<std::uint8_t>";
            else if (input.kind == "text")
                input.cpp = "std::string";
            else if (input.kind == "nativePath")
                input.cpp = "std::filesystem::path";
            else if (input.kind == "unsigned64") {
                input.cpp = argument.value("type", "std::uint64_t");
                require(input.cpp == "std::uint64_t" || input.cpp == "std::size_t",
                    "queued unsigned input requires uint64_t or size_t");
            } else
                throw std::runtime_error("unknown queued job input kind");
            inputs_.push_back(std::move(input));
        }
    }

    const Input& input(const std::string& name) const
    {
        const auto found = std::ranges::find_if(inputs_, [&](const Input& value) { return value.name == name; });
        require(found != inputs_.end(), "unknown queued job callback input");
        return *found;
    }

    void emitInput()
    {
        if (std::ranges::any_of(inputs_, [](const Input& value) { return value.kind == "nativePath"; }))
            out_ << "static_assert(std::is_same_v<std::filesystem::path::value_type, char>,\n"
                 << "    \"queued nativePath projection requires byte-valued native paths\");\n";
        out_ << "class JobInput final : public pl::HostedService {\npublic:\n";
        for (const auto& value : inputs_)
            out_ << "    " << value.cpp << " " << value.name << ";\n";
        out_ << "\n    JobInput(";
        for (std::size_t i = 0; i < inputs_.size(); ++i) {
            if (i)
                out_ << ", ";
            out_ << inputs_[i].cpp << " value_" << inputs_[i].name;
        }
        out_ << ")\n        : ";
        for (std::size_t i = 0; i < inputs_.size(); ++i) {
            if (i)
                out_ << ", ";
            out_ << inputs_[i].name << "(std::move(value_" << inputs_[i].name << "))";
        }
        out_ << " {}\n\n    std::string_view interfaceName() const noexcept override\n    {\n"
             << "        return " << Json(port_.sourceName).dump() << ";\n    }\n\n"
             << "    model::Result<pl::HostedServiceValue> invoke(std::string_view signature,\n"
             << "        std::span<const pl::HostedServiceValue> arguments) override\n    {\n";
        const auto& callbacks = descriptor_.at("callbacks");
        require(callbacks.is_array() && callbacks.size() == port_.methods.size() && callbacks.size() <= 32,
            "queued job callbacks must cover the input interface");
        std::set<std::string> names;
        for (const auto& callback : callbacks) {
            tools::exactObject(callback, {"source", "input", "kind"}, {}, "queued job callback");
            const auto name = identifier(callback.at("source"));
            require(names.insert(name).second, "duplicate queued job callback");
            const auto& method = service::lookup(program_, port_, name);
            const auto inputName = identifier(callback.at("input"));
            const auto& value = input(inputName);
            const auto kind = callback.at("kind").get<std::string>();
            require(method.result.arguments[1].name == "string", "queued job input callbacks require string errors");
            std::size_t parameters = 0;
            if (kind == "byteSlice")
                parameters = 2;
            else if (kind == "byteAt" || kind == "byteIndexOf")
                parameters = 1;
            require((kind == "byteSlice" || kind == "byteAt" || kind == "byteIndexOf" || kind == "byteLength" || kind == "unsignedWords") &&
                method.parameters.size() == parameters && std::ranges::all_of(method.parameters,
                    [](const Field& parameter) { return parameter.type.name == "int"; }),
                "queued job input callback shape mismatch");
            require((kind == "unsignedWords") == (value.kind == "unsigned64"),
                "queued unsigned input requires an unsignedWords callback");
            if (kind != "unsignedWords")
                require(method.result.arguments[0].name == (kind == "byteSlice" ? "ByteBuffer" : "int"),
                    "queued job callback payload mismatch");
            out_ << "        if (signature == \"" << name << "(";
            for (std::size_t i = 0; i < parameters; ++i)
                out_ << (i ? ",int" : "int");
            out_ << ")\") {\n            if (arguments.size() != " << parameters << ")\n"
                 << "                throw model::ExecutionFailure(\"invalid queued input callback arity\");\n";
            if (kind == "unsignedWords") {
                emitUnsignedWords(method, value);
                out_ << "        }\n";
                continue;
            }
            const auto bytes = "this->" + value.name + (value.kind == "nativePath" ? ".native()" : "");
            out_ << "            const auto& bytes = " << bytes << ";\n";
            if (kind == "byteAt") {
                out_ << "            const auto offset = std::get<std::int64_t>(arguments[0]);\n"
                     << "            const auto result = offset < 0 || static_cast<std::uint64_t>(offset) >= bytes.size()\n"
                     << "                ? std::int64_t(-1) : std::int64_t(static_cast<unsigned char>(bytes[static_cast<std::size_t>(offset)]));\n"
                     << "            return model::Result<pl::HostedServiceValue>::Success(result);\n";
            } else if (kind == "byteIndexOf") {
                out_ << "            const auto needle = std::get<std::int64_t>(arguments[0]);\n"
                     << "            if (needle < 0 || needle > 255 || bytes.size() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))\n"
                     << "                throw model::ExecutionFailure(\"invalid queued input byte search\");\n"
                     << "            const auto found = std::find_if(bytes.begin(), bytes.end(), [needle](auto value) {\n"
                     << "                return static_cast<unsigned char>(value) == needle;\n            });\n"
                     << "            const auto result = found == bytes.end() ? std::int64_t(-1) : static_cast<std::int64_t>(found - bytes.begin());\n"
                     << "            return model::Result<pl::HostedServiceValue>::Success(result);\n";
            } else if (kind == "byteLength") {
                out_ << "            if (bytes.size() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))\n"
                     << "                throw model::ExecutionFailure(\"queued input length exceeds a source integer\");\n"
                     << "            return model::Result<pl::HostedServiceValue>::Success(static_cast<std::int64_t>(bytes.size()));\n";
            } else {
                out_ << "            const auto offset = std::get<std::int64_t>(arguments[0]);\n"
                     << "            const auto count = std::get<std::int64_t>(arguments[1]);\n"
                     << "            if (offset < 0 || count < 0 || count > 1048576 ||\n"
                     << "                static_cast<std::uint64_t>(offset) > bytes.size() ||\n"
                     << "                static_cast<std::uint64_t>(count) > bytes.size() - static_cast<std::size_t>(offset))\n"
                     << "                throw model::ExecutionFailure(\"queued input slice exceeds its owned bounds\");\n"
                     << "            const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.data());\n"
                     << "            const auto slice = std::span<const std::uint8_t>(data, bytes.size()).subspan(\n"
                     << "                static_cast<std::size_t>(offset), static_cast<std::size_t>(count));\n"
                     << "            return model::Result<pl::HostedServiceValue>::Success(Value::fromBytes(slice));\n";
            }
            out_ << "        }\n";
        }
        out_ << "        throw model::ExecutionFailure(\"unknown queued input callback\");\n    }\n};\n\n";
    }

    void emitUnsignedWords(const Method& method, const Input& input)
    {
        const auto& words = service::findType(program_, method.result.arguments[0].name);
        require(words.kind == "Record" && words.fields.size() == 2 &&
            words.fields[0].name == "High" && words.fields[1].name == "Low" &&
            std::ranges::all_of(words.fields, [](const Field& field) {
                return field.visible && field.type.name == "uint32";
            }), "unsignedWords requires two uint32 fields High then Low");
        out_ << "            static_assert(sizeof(this->" << input.name << ") <= sizeof(std::uint64_t));\n"
             << "            const auto bits = static_cast<std::uint64_t>(this->" << input.name << ");\n"
             << "            const auto words = Value::fromRecord(" << Json(words.sourceName).dump() << ", {\n"
             << "                {\"High\", Value::fromUInt32(static_cast<std::uint32_t>(bits >> 32))},\n"
             << "                {\"Low\", Value::fromUInt32(static_cast<std::uint32_t>(bits))}\n"
             << "            });\n"
             << "            return model::Result<pl::HostedServiceValue>::Success(words);\n";
    }

    void emitByteResult()
    {
        const auto& mapping = descriptor_.at("byteResult");
        const auto message = identifier(descriptor_.at("error").at("message"));
        out_ << completion_ << " byteFailure(const Value& outcome)\n{\n"
             << "    if (outcome.outcome() == model::Outcome::Cancelled)\n"
             << "        return " << completion_ << "::Cancelled(std::string(outcome.error().field(\"" << message << "\").text()));\n"
             << "    return " << completion_ << "::Failure(decodeError(outcome.error()),\n"
             << "        std::string(outcome.error().field(\"" << message << "\").text()));\n}\n\n"
             << completion_ << " completion(const pl::HostedInstance& instance, model::TaskScope& scope, const Value& outcome)\n{\n"
             << "    if (outcome.outcome() != model::Outcome::Success)\n        return byteFailure(outcome);\n"
             << "    const auto expected = outcome.value().integer();\n"
             << "    if (expected < 0 || static_cast<std::uint64_t>(expected) > " << resultByteLimit_ << ")\n"
             << "        throw model::ExecutionFailure(\"queued byte result exceeds its selected bound\");\n"
             << "    const auto countResult = call(instance, scope, \"" << identifier(mapping.at("count")) << "\", {});\n"
             << "    if (countResult.outcome() != model::Outcome::Success)\n        return byteFailure(countResult);\n"
             << "    const auto count = countResult.value().integer();\n"
             << "    if (count < 0 || static_cast<std::uint64_t>(count) > " << resultChunkLimit_ << ")\n"
             << "        throw model::ExecutionFailure(\"queued byte snapshot count exceeds its selected bound\");\n"
             << "    std::vector<std::uint8_t> result;\n    result.reserve(static_cast<std::size_t>(expected));\n"
             << "    for (std::int64_t index = 0; index < count; ++index) {\n"
             << "        const auto chunk = call(instance, scope, \"" << identifier(mapping.at("read")) << "\", {index});\n"
             << "        if (chunk.outcome() != model::Outcome::Success)\n            return byteFailure(chunk);\n"
             << "        const auto bytes = chunk.value().bytes();\n"
             << "        if (bytes.size() > static_cast<std::size_t>(expected) - result.size())\n"
             << "            throw model::ExecutionFailure(\"queued byte result exceeds its declared length\");\n"
             << "        result.insert(result.end(), bytes.begin(), bytes.end());\n    }\n"
             << "    if (result.size() != static_cast<std::size_t>(expected))\n"
             << "        throw model::ExecutionFailure(\"queued byte snapshot length mismatch\");\n"
             << "    return " << completion_ << "::Success(std::move(result));\n}\n\n";
    }

    const Field& field(const std::string& name) const
    {
        const auto value = std::ranges::find_if(fault_.fields, [&](const Field& field) { return field.name == name; });
        require(value != fault_.fields.end(), "unknown queued job error field");
        return *value;
    }

    std::string errorValue(const Type& type, const Json& mapping, const std::string& expression)
    {
        const auto kind = mapping.at("kind").get<std::string>();
        if (kind == "int") {
            require(type.name == "int", "queued job integer error field mismatch");
            const auto cpp = qualified(mapping.value("type", "std::int64_t"));
            return "pl::hostedInteger<" + cpp + ">(" + expression + ")";
        }
        if (kind == "bool") {
            require(type.name == "bool", "queued job boolean error field mismatch");
            return expression + ".boolean()";
        }
        if (kind == "enum") {
            const auto& declaration = service::findType(program_, type.name);
            require(declaration.kind == "Enum", "queued job enum error field mismatch");
            const auto cpp = qualified(mapping.at("type"));
            const auto& values = mapping.at("values");
            require(values.is_object() && !values.empty() && values.size() == declaration.values.size(),
                "queued job enum mapping must cover every source value");
            std::string result = "[&]() -> " + cpp + " {\n";
            for (const auto& [source, target] : values.items()) {
                require(std::ranges::find(declaration.values, source) != declaration.values.end(),
                    "unknown queued job source enum value");
                result += "            if (" + expression + ".enumerator() == " + Json(source).dump() + ")\n"
                    "                return " + cpp + "::" + identifier(target) + ";\n";
            }
            return result + "            throw std::logic_error(\"unmapped queued job enum\");\n        }()";
        }
        if (kind == "optionalInt" || kind == "optionalEnum") {
            require(type.name == "Optional" && type.arguments.size() == 1,
                "queued job optional error field mismatch");
            auto nested = mapping;
            nested["kind"] = kind == "optionalInt" ? "int" : "enum";
            const auto cpp = qualified(mapping.value("type", "std::int64_t"));
            return "(" + expression + ".hasValue() ? std::optional<" + cpp + ">(" +
                errorValue(type.arguments[0], nested, expression + ".value()") + ") : std::nullopt)";
        }
        throw std::runtime_error("unknown queued job error projection kind");
    }

    void emitFault()
    {
        const auto& mapping = descriptor_.at("error");
        tools::exactObject(mapping, {"source", "type", "message", "fields"}, {}, "queued job error");
        require(fault_.kind == "Record", "queued job error must be a record");
        const auto message = identifier(mapping.at("message"));
        require(field(message).type.name == "string", "queued job message must be a string field");
        const auto& fields = mapping.at("fields");
        require(fields.is_array() && !fields.empty() && fields.size() <= 32,
            "queued job error requires bounded aggregate fields");
        out_ << qualified(mapping.at("type")) << " decodeError(const Value& value)\n{\n    return {\n";
        std::set<std::string> names;
        for (const auto& item : fields) {
            tools::exactObject(item, {"source", "kind"}, {"type", "values"}, "queued job error field");
            const auto name = identifier(item.at("source"));
            require(names.insert(name).second && name != message, "duplicate queued job error projection field");
            out_ << "        " << errorValue(field(name).type, item, "value.field(" + Json(name).dump() + ")") << ",\n";
        }
        out_ << "    };\n}\n\n";
    }

    void emitInvoke()
    {
        require(!descriptor_.contains("evaluationSteps") || descriptor_.at("evaluationSteps").is_number_unsigned(),
            "queued job evaluationSteps requires an unsigned integer");
        const auto evaluationSteps = descriptor_.value("evaluationSteps", std::uint64_t(65536));
        require(evaluationSteps > 0 && evaluationSteps <= 4194304,
            "queued job evaluationSteps must be between 1 and 4194304");
        out_ << "Value call(const pl::HostedInstance& instance, model::TaskScope& scope, std::string_view method,\n"
             << "    std::initializer_list<pl::HostedCallArgument> arguments)\n{\n"
             << "    const auto task = instance.startMethod(scope, method, {arguments.begin(), arguments.size()});\n"
             << "    if (!task.completed()) {\n        task.cancel();\n"
             << "        throw model::ExecutionFailure(\"queued source operation did not complete inline\");\n    }\n"
             << "    const auto result = task.result();\n    if (!result.is_success()) {\n"
             << "        if (const auto contextual = task.contextualFailure()) {\n";
        if (descriptor_.contains("exception")) {
            const auto& mapping = descriptor_.at("exception");
            tools::exactObject(mapping, {"source", "type"}, {"detailTypes"}, "queued job contextual exception");
            const auto& fault = service::findType(program_, mapping.at("source").get<std::string>());
            require(fault.kind == "Record" && fault.fields.size() >= 2 && fault.fields.size() <= 5 &&
                fault.fields.front().type.name == "Error" && std::ranges::all_of(fault.fields.begin() + 1,
                    fault.fields.end(), [](const Field& field) { return field.type.name == "int"; }),
                "queued job contextual exception requires an Error and one to four integers");
            out_ << "            try {\n                std::rethrow_exception(contextual);\n"
                 << "            } catch (const model::ContextualFailure& fault) {\n"
                 << "                if (std::string_view(fault.what()) != " << Json(fault.sourceName).dump()
                 << " || fault.count() != " << fault.fields.size() - 1 << ")\n                    throw;\n"
                 << "                throw " << qualified(mapping.at("type")) << "(fault.primary()";
            if (mapping.contains("detailTypes"))
                require(mapping.at("detailTypes").is_array() && mapping.at("detailTypes").size() == fault.fields.size() - 1,
                    "queued job exception detail type count mismatch");
            for (std::size_t i = 1; i < fault.fields.size(); ++i) {
                const auto type = mapping.contains("detailTypes") ? qualified(mapping.at("detailTypes")[i - 1]) : "std::int64_t";
                out_ << ", pl::hostedInteger<" << type << ">(Value::fromInteger(fault.detail(" << i - 1 << ")))";
            }
            out_ << ");\n            }\n";
        } else {
            out_ << "            std::rethrow_exception(contextual);\n";
        }
        out_ << "        }\n        throw model::ExecutionFailure(result.error());\n    }\n"
             << "    return result.value();\n}\n\n"
             << "template<class Action>\nauto withInvocation(const std::shared_ptr<JobInput>& input, Action action)\n{\n"
             << "    model::TaskOptions options;\n"
             << "    options.evaluationStepsPerSegment = " << evaluationSteps << ";\n"
             << "    model::TaskScope scope(options);\n"
             << "    const std::array<pl::HostedConstructorArgument, 1> constructor{\n"
             << "        std::static_pointer_cast<pl::HostedService>(input)};\n"
             ;
        if (byteResult_) {
            out_ << "    const auto reservation = model::ByteGraphBudget::reserve(model::ByteGraphBudget::defaultMaximumBytes);\n"
                 << "    if (!reservation.is_success())\n        throw model::ExecutionFailure(reservation.error());\n"
                 << "    const auto bound = pl::HostedInstance::bind(" << identifier(descriptor_.at("symbol"))
                 << ", constructor, model::defaultEvaluationSteps, {}, reservation.value());\n";
        } else {
            out_ << "    const auto bound = pl::HostedInstance::bind(" << identifier(descriptor_.at("symbol")) << ", constructor);\n";
        }
        out_
             << "    if (!bound.is_success())\n        throw model::ExecutionFailure(bound.error());\n"
             << "    return action(bound.value(), scope);\n}\n\n"
             << "Value invoke(const std::shared_ptr<JobInput>& input, std::string_view method,\n"
             << "    std::initializer_list<pl::HostedCallArgument> arguments)\n{\n"
             << "    return withInvocation(input, [&](const auto& instance, auto& scope) {\n"
             << "        return call(instance, scope, method, arguments);\n    });\n}\n\n";

    }

    void emitOutcome(const Method& method, const std::string& name, const std::string& result)
    {
        const auto message = identifier(descriptor_.at("error").at("message"));
        out_ << result << " " << name << "(const Value& outcome)\n{\n"
             << "    if (outcome.outcome() == model::Outcome::Cancelled)\n"
             << "        return " << result << "::Cancelled(std::string(outcome.error().field(\"" << message << "\").text()));\n"
             << "    if (outcome.outcome() == model::Outcome::Failure)\n"
             << "        return " << result << "::Failure(decodeError(outcome.error()),\n"
             << "            std::string(outcome.error().field(\"" << message << "\").text()));\n"
             << "    return " << result << "::Success(";
        const auto payload = method.result.arguments[0].name;
        if (payload == "void")
            out_ << "{}";
        else if (payload == "bool")
            out_ << "outcome.value().boolean()";
        else
            out_ << "pl::hostedInteger<" << qualified(descriptor_.value("resultType", "std::int64_t"))
                 << ">(outcome.value())";
        out_ << ");\n}\n\n";
    }

    const Program& program_;
    const Json& descriptor_;
    const Declaration& owner_;
    const Declaration& port_;
    const Declaration& fault_;
    std::vector<Input> inputs_;
    std::string status_;
    std::string completion_;
    std::string submission_;
    bool byteResult_ = false;
    std::uint64_t resultByteLimit_ = 0;
    std::uint64_t resultChunkLimit_ = 0;
    std::ostringstream out_;
};
}

std::string emitCppJob(const Program& program, const std::string& entry, const Json& descriptor)
{
    return JobEmitter(program, entry, descriptor).emit();
}
}
