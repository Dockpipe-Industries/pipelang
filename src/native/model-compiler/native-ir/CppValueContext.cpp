// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CppValueContext.hpp"
#include "CppContract.hpp"
#include "CppServiceModel.hpp"
#include <pipelang/model/collection.hpp>

#include <algorithm>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <sstream>

namespace pipelang::models::native_ir {
namespace {
using tools::Json;
using tools::require;

constexpr auto maximumElements = pipelang::model::maximumListElements;
constexpr auto maximumOwnedBytes = pipelang::model::maximumListBytes;
constexpr std::size_t maximumFrameBytes = 64 * 1024;

std::string scope(const Declaration& declaration)
{
    std::string result;
    for (const char character : declaration.sourceName)
        result += character == '.' ? "::" : std::string(1, character);
    return contract::qualified(result);
}

struct Shape {
    std::size_t slots = 1;
    std::size_t elements = 0;
};

struct Node {
    Type type;
    std::string name;
    std::string member;
    std::string countPath;
    Node* parent = nullptr;
    Node* count = nullptr;
    bool missing = false;
    bool derived = false;
    std::vector<std::unique_ptr<Node>> fields;
    std::unique_ptr<Node> element;
    std::string source;
    std::string native;
    std::string seen;
};

class ValueContextEmitter {
public:
    ValueContextEmitter(const Program& program, const Declaration& model, const Json& mapping)
        : program_(program), model_(model), mapping_(mapping) {}

    std::string generate()
    {
        tools::exactObject(mapping_, {"protocol", "header", "class", "modelHeader", "modelNamespace",
            "context", "error", "methods"}, {"evaluationSteps"}, "C++ value context");
        calculation_ = mapping_.at("protocol") == "pipelang.cpp-calculation-context.v1";
        require((calculation_ || model_.fields.empty()) && model_.baseClass.empty() && model_.interfaces.empty(),
            "value context requires a fieldless model");
        for (const auto& method : model_.methods) {
            if (method.constructor)
                require(method.parameters.empty() && method.body.empty() &&
                    (calculation_ || method.fieldInitializers.empty()),
                    "value context cannot bypass an authored constructor");
        }
        tools::exactObject(mapping_.at("context"), {"parameter", "fields"}, {}, "value context storage");
        tools::exactObject(mapping_.at("error"), {"member", "message"}, {}, "value context error");
        nativeClass_ = contract::qualified(mapping_.at("class"));
        modelNamespace_ = "::" + contract::qualified(mapping_.at("modelNamespace"));
        modelType_ = modelNamespace_ + "::source::" + scope(model_);
        errorMember_ = contract::identifier(mapping_.at("error").at("member"));
        message_ = contract::identifier(mapping_.at("error").at("message"));
        contextParameter_ = contract::identifier(mapping_.at("context").at("parameter"));
        steps_ = 65536;
        if (mapping_.contains("evaluationSteps")) {
            const auto& value = mapping_.at("evaluationSteps");
            require((value.is_number_unsigned() && value.get<std::uint64_t>() != 0) ||
                (value.is_number_integer() && !value.is_number_unsigned() && value.get<std::int64_t>() > 0),
                "value context evaluationSteps must be a positive size_t integer");
            const auto count = value.get<std::uint64_t>();
            require(count != 0 && count <= std::numeric_limits<std::size_t>::max(),
                "value context evaluationSteps exceeds size_t");
            steps_ = static_cast<std::size_t>(count);
        }
        helper_ = "pipelang_value_context_" + tools::sha256(nativeClass_ + model_.sourceName);
        out_ << "// Generated from a checked PipeLang value context.\n#include <"
             << contract::headerPath(mapping_.at("header")) << ">\n#include <"
             << contract::headerPath(mapping_.at("modelHeader")) << ">\n"
             << "#include <algorithm>\n#include <array>\n#include <bit>\n#include <cstddef>\n#include <cstdint>\n#include <cstring>\n"
             << "#include <limits>\n#include <string>\n"
             << "#include <type_traits>\n#include <utility>\n\nnamespace " << helper_ << " {\n";
        scalarHelpers();
        const auto& methods = mapping_.at("methods");
        require(methods.is_array() && !methods.empty() && methods.size() <= 64,
            "value context requires one through 64 methods");
        if (std::ranges::any_of(methods, [](const Json& method) { return method.value("reusePureModel", false); })) {
            require(!calculation_, "calculation context cannot reuse a model");
            out_ << "\nstatic const " << modelType_ << "& pureModel()\n{\n"
                 << "    thread_local const " << modelType_ << " model([] {\n"
                 << "        pipelang::model::TaskOptions options;\n"
                 << "        options.evaluationStepsPerSegment = " << steps_ << "ULL;\n"
                 << "        return options;\n"
                 << "    }());\n"
                 << "    return model;\n}\n";
        }
        out_ << "}\n\n";
        std::set<std::string> names;
        for (const auto& binding : methods) {
            const auto name = contract::identifier(binding.at("name"));
            require(names.insert(name).second, "duplicate value context native method");
            emitMethod(binding);
            require(out_.tellp() <= (4U << 20), "value context projection exceeds 4 MiB");
        }
        return out_.str();
    }

private:
    const Declaration& declaration(const Type& type) const
    {
        return service::findType(program_, type.name);
    }

    bool scalar(const Type& type) const
    {
        if (!type.arguments.empty())
            return false;
        if (type.name == "int" || type.name == "uint32" || type.name == "bool" ||
            type.name == "float" || type.name == "float32")
            return true;
        const auto found = std::ranges::find(program_.declarations, type.name, &Declaration::name);
        return found != program_.declarations.end() && found->kind == "Enum";
    }

    std::string cpp(const Type& type) const
    {
        if (type.name == "int")
            return "std::int64_t";
        if (type.name == "uint32")
            return "std::uint32_t";
        if (type.name == "bool")
            return "bool";
        if (type.name == "float")
            return "double";
        if (type.name == "float32")
            return "float";
        if (type.name == "CancellationToken")
            return "pipelang::model::CancellationToken";
        const auto& value = declaration(type);
        require(value.kind == "Record" || value.kind == "Enum", "unsupported value context type");
        return modelNamespace_ + "::source::" + scope(value);
    }

    Shape shape(const Type& type, std::size_t depth = 0) const
    {
        require(depth <= 32, "value context depth exceeds 32");
        if (scalar(type))
            return {};
        const auto add = [](std::size_t first, std::size_t second) {
            require(first <= maximumElements && second <= maximumElements - first,
                "value context exceeds 4096 logical scalar/collection slots");
            return first + second;
        };
        if (type.name == "FixedArray") {
            require(type.arguments.size() == 1 && type.fixedExtent && *type.fixedExtent <= maximumElements,
                "value context requires a bounded FixedArray");
            const auto child = shape(type.arguments.front(), depth + 1);
            const auto extent = *type.fixedExtent;
            require(extent == 0 || (child.slots <= maximumElements / extent &&
                child.elements < maximumElements && 1 + child.elements <= maximumElements / extent),
                "value context exceeds 4096 logical scalar/collection slots");
            return {std::max(std::size_t{1}, extent * child.slots), extent * (1 + child.elements)};
        }
        const auto& record = declaration(type);
        require(record.kind == "Record" && type.arguments.empty(),
            "value context supports only scalar, record and fixed-array values");
        Shape result{0, 0};
        for (const auto& field : record.fields) {
            const auto child = shape(field.type, depth + 1);
            result.slots = add(result.slots, child.slots);
            result.elements = add(result.elements, child.elements);
        }
        result.slots = std::max(std::size_t{1}, result.slots);
        require(result.slots <= maximumOwnedBytes / 8, "value context exceeds owned byte ceiling");
        return result;
    }

    std::string temporary(const std::string& purpose)
    {
        return "pl_" + purpose + "_" + std::to_string(next_++);
    }

    std::unique_ptr<Node> build(const Type& type, const Json& specification, Node* parent,
        const std::string& name, std::size_t depth = 0)
    {
        require(depth <= 32 && ++mappingNodes_ <= 8192, "value context mapping complexity exceeded");
        auto node = std::make_unique<Node>();
        node->type = type;
        node->parent = parent;
        node->name = name;
        if (specification.is_string()) {
            require(scalar(type), "record and sequence fields require structured mappings");
            node->member = contract::identifier(specification);
            return node;
        }
        require(specification.is_object(), "value context field mapping must be an object or identifier");
        if (type.name == "FixedArray") {
            tools::exactObject(specification, {"member", "count"}, {"element"}, "value context sequence");
            node->member = contract::identifier(specification.at("member"));
            node->countPath = tools::text(specification.at("count"), "logical count path", 512);
            require(!node->countPath.empty(), "empty value context logical count path");
            if (scalar(type.arguments.front())) {
                require(!specification.contains("element"), "scalar sequence cannot have an element record mapping");
            } else {
                require(specification.contains("element"), "record sequence requires an element mapping");
                node->element = build(type.arguments.front(), specification.at("element"), node.get(), "[]", depth + 1);
            }
            return node;
        }
        if (scalar(type)) {
            tools::exactObject(specification, {"member"}, {}, "value context scalar");
            node->member = contract::identifier(specification.at("member"));
            return node;
        }
        tools::exactObject(specification, {"fields"}, {"member"}, "value context record");
        if (specification.contains("member"))
            node->member = contract::identifier(specification.at("member"));
        const auto& record = declaration(type);
        require(record.kind == "Record" && specification.at("fields").is_object(), "value context requires a record field map");
        const auto& fields = specification.at("fields");
        for (const auto& [key, ignored] : fields.items()) {
            (void)ignored;
            require(std::ranges::find(record.fields, key, &Field::name) != record.fields.end(),
                "unknown value context field " + key);
        }
        for (const auto& field : record.fields) {
            if (fields.contains(field.name)) {
                node->fields.push_back(build(field.type, fields.at(field.name), node.get(), field.name, depth + 1));
            } else {
                auto missing = std::make_unique<Node>();
                missing->type = field.type;
                missing->name = field.name;
                missing->parent = node.get();
                missing->missing = true;
                node->fields.push_back(std::move(missing));
            }
        }
        return node;
    }

    Node& path(Node& start, std::string value) const
    {
        Node* current = &start;
        std::size_t begin = 0;
        while (begin < value.size()) {
            const auto end = value.find('.', begin);
            const auto name = value.substr(begin, end - begin);
            contract::identifier(name);
            const auto field = std::ranges::find_if(current->fields, [&](const auto& candidate) { return candidate->name == name; });
            require(field != current->fields.end(), "unknown value context path " + value);
            current = field->get();
            if (end == std::string::npos)
                return *current;
            begin = end + 1;
        }
        throw std::runtime_error("empty value context path");
    }

    void link(Node& node, Node& root)
    {
        if (!node.countPath.empty()) {
            auto* record = node.parent;
            require(record, "sequence must belong to a record");
            if (node.countPath.starts_with("$."))
                node.count = &path(root, node.countPath.substr(2));
            else
                node.count = &path(*record, node.countPath);
            require(node.count->type.name == "int" || node.count->type.name == "uint32",
                "logical count must be int or uint32");
            if (node.count->missing)
                node.count->derived = true;
        }
        for (auto& field : node.fields)
            link(*field, root);
        if (node.element)
            link(*node.element, root);
    }

    void complete(const Node& node, std::set<std::string>& targets, const std::string& parent,
        bool receiver = true) const
    {
        require(!node.missing || node.derived, "missing value context field " + node.name);
        const auto native = node.member.empty() ? parent : parent + "." + node.member;
        if (!node.missing && (scalar(node.type) || node.type.name == "FixedArray")) {
            require(targets.insert(native).second, "value context native fields overlap");
            require(!receiver || native != "." + errorMember_, "value context storage overlaps legacy error member");
        }
        for (const auto& field : node.fields)
            complete(*field, targets, native, receiver);
        if (node.element)
            complete(*node.element, targets, native + "[]", receiver);
    }

    void scalarPass(Node& node, const std::string& source, const std::string& native, bool encode)
    {
        node.source = source;
        node.native = node.member.empty() ? native : native + "." + node.member;
        if (node.type.name == "FixedArray")
            return;
        if (scalar(node.type)) {
            if (node.derived) {
                node.seen = temporary("count_seen");
                out_ << "        bool " << node.seen << " = false;\n";
            } else if (encode) {
                out_ << "        " << node.native << " = " << helper_ << "::scalar<std::remove_cvref_t<decltype("
                     << node.native << ")>>(" << source << ");\n";
            } else {
                out_ << "        " << source << " = " << helper_ << "::scalar<" << cpp(node.type)
                     << ">(" << node.native << ");\n";
            }
            return;
        }
        for (auto& field : node.fields)
            scalarPass(*field, source + "." + field->name, node.native, encode);
    }

    void checkOutputStorage(const Node& node, const std::string& parent)
    {
        if (node.missing || node.derived)
            return;
        const auto native = node.member.empty() ? parent : parent + "." + node.member;
        if (node.type.name == "FixedArray") {
            out_ << "        if (" << helper_ << "::containsAddress(" << native << ", pl_output_address))\n"
                 << "            return false;\n";
            if (node.element && hasSequence(*node.element)) {
                const auto index = temporary("storage_index");
                out_ << "        for (std::size_t " << index << " = 0; " << index << " < " << native << ".size() && "
                     << index << " < " << *node.type.fixedExtent << "; ++" << index << ") {\n";
                checkOutputStorage(*node.element, native + ".at(" + index + ")");
                out_ << "        }\n";
            }
        }
        for (const auto& field : node.fields)
            checkOutputStorage(*field, native);
    }

    static bool hasSequence(const Node& node)
    {
        if (node.type.name == "FixedArray")
            return true;
        return std::ranges::any_of(node.fields, [](const auto& field) { return hasSequence(*field); });
    }

    void arrays(Node& node, bool encode)
    {
        if (node.type.name != "FixedArray") {
            for (auto& field : node.fields)
                arrays(*field, encode);
            return;
        }
        const auto extent = *node.type.fixedExtent;
        const auto count = temporary("count");
        const auto index = temporary("index");
        if (encode) {
            out_ << "        const auto " << count << " = " << node.count->source << ";\n"
                 << "        if (!std::in_range<std::size_t>(" << count << ") || static_cast<std::size_t>("
                 << count << ") > " << extent << ")\n"
                 << "            throw pipelang::model::ExecutionFailure(\"value context sequence count outside capacity\");\n";
            if (node.count->derived)
                out_ << "        " << node.count->seen << " = true;\n";
            out_ << "        " << node.native << ".resize(static_cast<std::size_t>(" << count << "));\n";
        } else {
            out_ << "        const auto " << count << " = " << node.native << ".size();\n";
            if (node.count->derived) {
                out_ << "        if (!" << node.count->seen << ") {\n"
                     << "            " << node.count->source << " = " << helper_ << "::scalar<"
                     << cpp(node.count->type) << ">(" << count << ");\n"
                     << "            " << node.count->seen << " = true;\n"
                     << "        } else if (!std::cmp_equal(" << node.count->source << ", " << count << ")) {\n"
                     << "            throw pipelang::model::ExecutionFailure(\"value context sequences disagree on logical count\");\n"
                     << "        }\n";
            } else {
                out_ << "        if (!std::cmp_equal(" << node.count->source << ", " << count << "))\n"
                     << "            throw pipelang::model::ExecutionFailure(\"value context sequence size mismatch\");\n";
            }
        }
        if (extent == 0)
            return;
        out_ << "        for (std::size_t " << index << " = 0; " << index << " < static_cast<std::size_t>("
             << count << ")" << (encode ? "" : " && " + index + " < " + std::to_string(extent))
             << "; ++" << index << ") {\n";
        if (node.element) {
            const auto item = temporary("item");
            if (encode)
                out_ << "        const auto " << item << " = " << node.source << ".at(" << index << ");\n";
            else
                out_ << "        " << cpp(node.type.arguments.front()) << " " << item << ";\n";
            scalarPass(*node.element, item, node.native + ".at(" + index + ")", encode);
            arrays(*node.element, encode);
            checkDerived(*node.element);
            if (!encode)
                out_ << "        " << node.source << ".set(" << index << ", std::move(" << item << "));\n";
        } else if (encode) {
            out_ << "        " << node.native << ".at(" << index << ") = " << helper_
                 << "::scalar<typename std::remove_cvref_t<decltype(" << node.native << ")>::value_type>("
                 << node.source << ".at(" << index << "));\n";
        } else {
            out_ << "        " << node.source << ".set(" << index << ", " << helper_ << "::scalar<"
                 << cpp(node.type.arguments.front()) << ">(" << node.native << ".at(" << index << ")));\n";
        }
        out_ << "        }\n";
    }

    void checkDerived(Node& node)
    {
        if (node.derived)
            out_ << "        if (!" << node.seen << " && " << node.source << " != 0)\n"
                 << "            throw pipelang::model::ExecutionFailure(\"value context logical count has no storage\");\n";
        for (auto& field : node.fields)
            checkDerived(*field);
    }

    void decode(Node& node, const std::string& source, const std::string& native)
    {
        scalarPass(node, source, native, false);
        arrays(node, false);
        checkDerived(node);
    }

    void encode(Node& node, const std::string& source, const std::string& native)
    {
        scalarPass(node, source, native, true);
        arrays(node, true);
        checkDerived(node);
    }

    std::string rowTemporaries(const Node& node, unsigned copies) const
    {
        std::string result;
        if (node.element && *node.type.fixedExtent != 0)
            result += " + " + std::to_string(copies) + " * sizeof(" + cpp(node.element->type) + ")";
        for (const auto& field : node.fields)
            result += rowTemporaries(*field, copies);
        if (node.element)
            result += rowTemporaries(*node.element, copies);
        return result;
    }

    Type pathType(Type current, const std::string& value) const
    {
        std::size_t begin = 0;
        for (;;) {
            const auto end = value.find('.', begin);
            const auto name = value.substr(begin, end - begin);
            contract::identifier(name);
            const auto& record = declaration(current);
            require(record.kind == "Record", "value context path must traverse records");
            const auto field = std::ranges::find(record.fields, name, &Field::name);
            require(field != record.fields.end(), "unknown value context path " + value);
            current = field->type;
            if (end == std::string::npos)
                return current;
            begin = end + 1;
        }
    }

    /// Refuse incompatible resumable operations before emitting any projection.
    void validateCalculation(const Json& binding, const Method& begin, const Method& finish) const
    {
        const auto stepName = contract::identifier(binding.at("step"));
        const auto& step = service::lookup(program_, model_, stepName);
        require(binding.at("begin") != binding.at("step") && binding.at("begin") != binding.at("finish") &&
            binding.at("step") != binding.at("finish"), "calculation context requires distinct operations");
        require(!begin.pure && !step.pure && finish.pure,
            "calculation context requires mutable Begin/Step and pure Finish");
        require(begin.result.arguments.front().name == "void" && begin.result.arguments.front().arguments.empty(),
            "calculation context Begin must return Result<void,Fault>");
        require(step.result.arguments.front().name == "bool" && step.result.arguments.front().arguments.empty(),
            "calculation context Step must return Result<bool,Fault>");
        require(begin.result.arguments.back() == finish.result.arguments.back() &&
            step.result.arguments.back() == finish.result.arguments.back(),
            "calculation context fault types must agree");
        const auto tokenCount = std::ranges::count_if(begin.parameters, [](const Field& parameter) {
            return parameter.type.name == "CancellationToken" && parameter.type.arguments.empty();
        });
        require(tokenCount == 1, "calculation context Begin requires exactly one cancellation token");
        const auto tokenOnly = [](const Method& method) {
            return method.parameters.size() == 1 && method.parameters.front().type.name == "CancellationToken" &&
                method.parameters.front().type.arguments.empty();
        };
        require(tokenOnly(step) && tokenOnly(finish),
            "calculation context Step/Finish require only a cancellation token");
        const auto& turns = binding.at("maximumTurns");
        require((turns.is_number_unsigned() && turns.get<std::uint64_t>() != 0) ||
            (turns.is_number_integer() && !turns.is_number_unsigned() && turns.get<std::int64_t>() > 0),
            "calculation context maximumTurns must be a positive size_t integer");
        require(turns.get<std::uint64_t>() <= std::numeric_limits<std::size_t>::max(),
            "calculation context maximumTurns exceeds size_t");
    }

    std::string calculationToken(const Method& begin,
        const std::map<std::string, std::string>& expressions) const
    {
        const auto token = std::ranges::find_if(begin.parameters, [](const Field& parameter) {
            return parameter.type.name == "CancellationToken";
        });
        return expressions.at(token->name);
    }

    /// Emit private turns. Each model invocation owns its unchanged segment budget.
    void emitCalculation(const Json& binding, const Method& begin,
        const std::map<std::string, std::string>& expressions,
        const std::string& call)
    {
        const auto step = contract::identifier(binding.at("step"));
        const auto token = calculationToken(begin, expressions);
        out_ << "        {\n            const auto pl_begin = " << call << ";\n"
             << "            if (!pl_begin.is_success()) {\n"
             << "                this->" << errorMember_ << " = pl_begin.error();\n"
             << "                return false;\n            }\n"
             << "            if (!pl_begin.value().is_success()) {\n"
             << "                this->" << errorMember_ << " = pl_begin.value().error()." << message_ << ";\n"
             << "                return false;\n            }\n        }\n"
             << "        for (std::size_t pl_turn = 0;; ++pl_turn) {\n"
             << "            if (pl_turn == " << binding.at("maximumTurns").get<std::uint64_t>() << "ULL) {\n"
             << "                this->" << errorMember_ << " = \"calculation context turn limit exceeded\";\n"
             << "                return false;\n            }\n"
             << "            const auto pl_step = pl_model." << step << "(" << token << ");\n"
             << "            if (!pl_step.is_success()) {\n"
             << "                this->" << errorMember_ << " = pl_step.error();\n"
             << "                return false;\n            }\n"
             << "            if (!pl_step.value().is_success()) {\n"
             << "                this->" << errorMember_ << " = pl_step.value().error()." << message_ << ";\n"
             << "                return false;\n            }\n"
             << "            if (pl_step.value().value())\n                break;\n        }\n";
    }

    void emitMethod(const Json& binding)
    {
        if (calculation_) {
            tools::exactObject(binding, {"name", "begin", "step", "finish", "maximumTurns", "arguments", "publication"},
                {"output", "preserveStorage"}, "calculation context method");
        } else {
            tools::exactObject(binding, {"name", "source", "arguments", "publication"},
                {"output", "preserveStorage", "reusePureModel"}, "value context method");
        }
        const bool preserveStorage = binding.value("preserveStorage", false);
        const bool reusePureModel = binding.value("reusePureModel", false);
        const auto name = contract::identifier(binding.at("name"));
        const auto source = contract::identifier(binding.at(calculation_ ? "finish" : "source"));
        const auto& method = service::lookup(program_, model_, source);
        const auto begin = calculation_ ? contract::identifier(binding.at("begin")) : source;
        const auto& inputMethod = service::lookup(program_, model_, begin);
        if (calculation_)
            validateCalculation(binding, inputMethod, method);
        require(!reusePureModel || method.pure, "value context model reuse requires a pure operation");
        const auto context = std::ranges::find(inputMethod.parameters, contextParameter_, &Field::name);
        require(context != inputMethod.parameters.end() && declaration(context->type).kind == "Record",
            "value context method requires its named record parameter");
        shape(context->type);
        auto storage = build(context->type, Json{{"fields", mapping_.at("context").at("fields")}}, nullptr, "");
        link(*storage, *storage);
        std::set<std::string> targets;
        complete(*storage, targets, "");
        const auto& result = declaration(method.result.arguments.front());
        require(result.kind == "Record", "value context requires a record result payload");
        const auto publication = tools::text(binding.at("publication"), "publication path", 512);
        require(pathType(method.result.arguments.front(), publication) == context->type,
            "value context publication type must match its input context");
        const auto& fault = declaration(method.result.arguments.back());
        const auto message = std::ranges::find(fault.fields, message_, &Field::name);
        require(fault.kind == "Record" && message != fault.fields.end() && message->type.name == "string",
            "value context fault requires its typed string message field");
        shape(method.result.arguments.front());
        const auto& arguments = binding.at("arguments");
        require(arguments.is_array() && arguments.size() <= 16, "invalid value context argument count");
        std::set<std::string> sourceNames{contextParameter_};
        std::set<std::string> nativeNames;
        std::map<std::string, std::string> expressions{{contextParameter_, "pl_before"}};
        std::vector<std::string> declarations;
        std::vector<std::pair<const Field*, const Json*>> values;
        for (const auto& argument : arguments) {
            const auto parameterName = contract::identifier(argument.at("source"));
            require(sourceNames.insert(parameterName).second, "duplicate value context source argument");
            const auto parameter = std::ranges::find(inputMethod.parameters, parameterName, &Field::name);
            require(parameter != inputMethod.parameters.end(), "unknown value context source argument");
            if (argument.contains("role")) {
                tools::exactObject(argument, {"source", "role"}, {}, "value context default token");
                require(argument.at("role") == "none" && parameter->type.name == "CancellationToken",
                    "value context default role requires CancellationToken");
                expressions.emplace(parameterName, "pipelang::model::CancellationToken{}");
                continue;
            }
            tools::exactObject(argument, {"source", "name", "type"}, {"byReference", "fields"}, "value context argument");
            const auto nativeName = contract::identifier(argument.at("name"));
            require(!nativeName.starts_with("pl_"), "value context argument uses reserved generated prefix");
            require(nativeNames.insert(nativeName).second, "duplicate value context native argument");
            const auto type = contract::qualified(argument.at("type"));
            bool reference = false;
            if (argument.contains("byReference")) {
                require(argument.at("byReference").is_boolean(), "value context byReference must be Boolean");
                reference = argument.at("byReference").get<bool>();
            }
            declarations.push_back((reference ? "const " : "") + type + (reference ? "& " : " ") + nativeName);
            expressions.emplace(parameterName, "pl_argument_" + nativeName);
            values.emplace_back(&*parameter, &argument);
        }
        require(sourceNames.size() == inputMethod.parameters.size(), "value context argument mapping is incomplete");
        std::string outputName;
        std::string outputType;
        std::string outputPath;
        Type outputSource;
        if (binding.contains("output")) {
            const auto& output = binding.at("output");
            tools::exactObject(output, {"name", "type", "source"}, {}, "value context output");
            outputName = contract::identifier(output.at("name"));
            require(!outputName.starts_with("pl_"), "value context output uses reserved generated prefix");
            outputType = contract::qualified(output.at("type"));
            outputPath = tools::text(output.at("source"), "output path", 512);
            outputSource = pathType(method.result.arguments.front(), outputPath);
            require(scalar(outputSource), "value context output requires a scalar payload");
            require(nativeNames.insert(outputName).second, "value context output overlaps an argument");
            declarations.push_back(outputType + "* " + outputName);
        }
        out_ << "bool " << nativeClass_ << "::" << name << "(";
        for (std::size_t index = 0; index < declarations.size(); ++index) {
            if (index)
                out_ << ", ";
            out_ << declarations[index];
        }
        out_ << ")\n{\n";
        if (!outputName.empty()) {
            // Read potentially aliased arguments before writing the failure default.
            out_ << "    if (" << outputName << ") {\n"
                 << "        const auto pl_output_address = reinterpret_cast<std::uintptr_t>(" << outputName << ");\n"
                 << "        if (pl_output_address - reinterpret_cast<std::uintptr_t>(this) < sizeof(*this))\n"
                 << "            return false;\n";
            checkOutputStorage(*storage, "std::as_const(*this)");
            out_ << "    }\n"
                 << "    struct OutputGuard {\n        " << outputType << "* target;\n"
                 << "        ~OutputGuard() {\n            if (target)\n                *target = {};\n        }\n"
                 << "    } pl_failure_output{" << outputName << "};\n";
        }
        out_ << "    static_assert(std::is_copy_constructible_v<" << nativeClass_ << ">);\n"
             << "    static_assert(std::is_same_v<std::remove_cvref_t<decltype(this->" << errorMember_ << ")>, std::string>);\n"
             << "    try {\n        " << cpp(context->type) << " pl_before;\n";
        decode(*storage, "pl_before", "std::as_const(*this)");
        std::string argumentRows;
        for (const auto& [parameter, specification] : values) {
            const auto name = contract::identifier(specification->at("name"));
            const auto local = "pl_argument_" + name;
            if (parameter->type.name == "CancellationToken") {
                require(!specification->contains("fields"), "token cannot have record fields");
                out_ << "        static_assert(std::is_same_v<std::remove_cvref_t<decltype(" << name
                     << ")>, pipelang::model::CancellationToken>);\n        auto " << local << " = " << name << ";\n";
            } else if (scalar(parameter->type)) {
                require(!specification->contains("fields"), "scalar argument cannot have record fields");
                out_ << "        const auto " << local << " = " << helper_ << "::scalar<"
                     << cpp(parameter->type) << ">(" << name << ");\n";
            } else {
                shape(parameter->type);
                require(specification->contains("fields"), "record argument requires its field mapping");
                auto input = build(parameter->type, Json{{"fields", specification->at("fields")}}, nullptr, "");
                link(*input, *input);
                std::set<std::string> members;
                complete(*input, members, "", false);
                out_ << "        " << cpp(parameter->type) << " " << local << ";\n";
                decode(*input, local, "std::as_const(" + name + ")");
                argumentRows += rowTemporaries(*input, 1);
            }
        }
        std::string call = "pl_model." + begin + "(";
        for (std::size_t index = 0; index < inputMethod.parameters.size(); ++index) {
            if (index)
                call += ", ";
            call += expressions.at(inputMethod.parameters[index].name);
        }
        call += ")";
        if (reusePureModel) {
            out_ << "        const auto& pl_model = " << helper_ << "::pureModel();\n";
        } else {
            out_ << "        pipelang::model::TaskOptions pl_options;\n"
                 << "        pl_options.evaluationStepsPerSegment = " << steps_ << "ULL;\n"
                 << "        " << modelType_ << " pl_model(pl_options);\n";
        }
        std::string calculationReplies;
        if (calculation_) {
            emitCalculation(binding, inputMethod, expressions, call);
            const auto step = contract::identifier(binding.at("step"));
            calculationReplies = ", sizeof(decltype(" + call + ")), sizeof(decltype(pl_model." + step +
                "(" + calculationToken(inputMethod, expressions) + ")))";
            call = "pl_model." + source + "(" + calculationToken(inputMethod, expressions) + ")";
        }
        out_ << "        const auto pl_reply = " << call << ";\n"
             << "        static_assert(sizeof(*this) + sizeof(pl_model) + sizeof(pl_before) + ";
        if (calculation_)
            out_ << "std::max({sizeof(pl_reply)" << calculationReplies << "})";
        else
            out_ << "sizeof(pl_reply)";
        for (const auto& [parameter, specification] : values) {
            (void)parameter;
            out_ << " + sizeof(pl_argument_" << contract::identifier(specification->at("name")) << ")";
        }
        // Reserve conservative record-element temporaries in addition to the
        // exact C++ object sizes; this is a context frame guard, not a cap raise.
        if (preserveStorage)
            out_ << " + sizeof(" << helper_ << "::ScalarUpdates)";
        out_ << rowTemporaries(*storage, 2) << argumentRows << " + 256 <= " << maximumFrameBytes
             << ", \"value context exceeds 64 KiB frame ceiling\");\n";
        if (!method.pure) {
            out_ << "        if (!pl_reply.is_success()) {\n            this->" << errorMember_
                 << " = pl_reply.error();\n            return false;\n        }\n"
                 << "        const auto& pl_domain = pl_reply.value();\n";
        } else {
            out_ << "        const auto& pl_domain = pl_reply;\n";
        }
        out_ << "        if (!pl_domain.is_success()) {\n            this->" << errorMember_
             << " = pl_domain.error()." << message_ << ";\n            return false;\n        }\n";
        if (preserveStorage) {
            const auto after = "pl_domain.value()." + checkedPath(publication);
            out_ << "        " << helper_ << "::ScalarUpdates pl_updates;\n"
                 << "        const bool pl_fits = [&] {\n";
            stageScalars(*storage, "pl_before", after, "(*this)", {});
            out_ << "            return true;\n        }();\n"
                 << "        if (pl_fits) {\n";
            if (!outputName.empty())
                out_ << "            const auto pl_output = " << helper_ << "::scalar<" << outputType
                     << ">(pl_domain.value()." << checkedPath(outputPath) << ");\n";
            out_ << "            pl_updates.publish();\n"
                 << "            this->" << errorMember_ << ".clear();\n";
            if (!outputName.empty())
                out_ << "            if (" << outputName << ")\n                *" << outputName << " = pl_output;\n"
                 << "            pl_failure_output.target = nullptr;\n";
            out_ << "            return true;\n        }\n";
        }
        out_ << "        auto pl_next = *this;\n";
        encode(*storage, "pl_domain.value()." + checkedPath(publication), "pl_next");
        std::map<std::string, std::vector<Node*>> roots;
        nativeRoots(*storage, roots);
        std::map<std::string, std::string> changed;
        for (const auto& [member, nodes] : roots) {
            const auto flag = temporary("changed");
            changed.emplace(member, flag);
            out_ << "        static_assert(std::is_nothrow_move_assignable_v<std::remove_cvref_t<decltype(this->"
                 << member << ")>>, \"value context member publication must not throw\");\n"
                 << "        const bool " << flag << " = [&] {\n";
            for (const auto* node : nodes)
                differences(*node, "pl_before", "pl_domain.value()." + checkedPath(publication), {});
            out_ << "            return false;\n        }();\n";
        }
        if (!outputName.empty())
            out_ << "        const auto pl_output = " << helper_ << "::scalar<" << outputType
                 << ">(pl_domain.value()." << checkedPath(outputPath) << ");\n";
        for (const auto& [member, flag] : changed)
            out_ << "        if (" << flag << ")\n            this->" << member << " = std::move(pl_next." << member << ");\n";
        out_ << "        this->" << errorMember_ << ".clear();\n";
        if (!outputName.empty())
            out_ << "        if (" << outputName << ")\n            *" << outputName << " = pl_output;\n"
             << "        pl_failure_output.target = nullptr;\n";
        out_ << "        return true;\n    } catch (const pipelang::model::ExecutionFailure& pl_error) {\n"
             << "        this->" << errorMember_ << " = pl_error.what();\n        return false;\n    }\n}\n\n";
    }

    std::string checkedPath(const std::string& value) const
    {
        std::size_t begin = 0;
        for (;;) {
            const auto end = value.find('.', begin);
            contract::identifier(value.substr(begin, end - begin));
            if (end == std::string::npos)
                return value;
            begin = end + 1;
        }
    }

    void nativeRoots(Node& node, std::map<std::string, std::vector<Node*>>& roots) const
    {
        if (!node.member.empty()) {
            roots[node.member].push_back(&node);
            return;
        }
        for (auto& field : node.fields)
            nativeRoots(*field, roots);
    }

    std::string sourcePath(const Node& node, const std::string& root,
        const std::map<const Node*, std::string>& indices) const
    {
        std::vector<const Node*> path;
        for (auto* current = &node; current->parent; current = current->parent)
            path.push_back(current);
        std::string result = root;
        for (auto current = path.rbegin(); current != path.rend(); ++current) {
            if ((*current)->name == "[]")
                result += ".at(" + indices.at((*current)->parent) + ")";
            else
                result += "." + (*current)->name;
        }
        return result;
    }

    // A changed extent requires replacement storage. Never mutate the receiver
    // before all field conversions and the caller's optional output succeed.
    void stageScalars(const Node& node,
        const std::string& before,
        const std::string& after,
        const std::string& parent,
        std::map<const Node*, std::string> indices)
    {
        const auto native = node.member.empty() ? parent : parent + "." + node.member;
        const auto stage = [&](const std::string& target, const std::string& oldValue, const std::string& newValue) {
            out_ << "            if (!" << helper_ << "::same(" << oldValue << ", " << newValue << ") &&\n"
                 << "                !pl_updates.stage(" << target << ", " << newValue << "))\n"
                 << "                return false;\n";
        };
        if (scalar(node.type)) {
            if (!node.derived)
                stage(native, sourcePath(node, before, indices), sourcePath(node, after, indices));
            return;
        }
        if (node.type.name != "FixedArray") {
            for (const auto& field : node.fields)
                stageScalars(*field, before, after, native, indices);
            return;
        }
        const auto count = sourcePath(*node.count, after, indices);
        out_ << "            if (" << native << ".size() > " << *node.type.fixedExtent
             << " || !std::cmp_equal(" << count << ", " << native << ".size()))\n"
             << "                return false;\n";
        if (*node.type.fixedExtent == 0)
            return;
        const auto index = temporary("stage_index");
        out_ << "            for (std::size_t " << index << " = 0; " << index
             << " < " << native << ".size(); ++" << index << ") {\n";
        const auto item = ".at(" + index + ")";
        if (node.element) {
            indices.emplace(&node, index);
            stageScalars(*node.element, before, after, native + item, std::move(indices));
        } else {
            stage(native + item, sourcePath(node, before, indices) + item, sourcePath(node, after, indices) + item);
        }
        out_ << "            }\n";
    }

    void differences(const Node& node, const std::string& before, const std::string& after,
        std::map<const Node*, std::string> indices)
    {
        if (scalar(node.type)) {
            if (!node.derived)
                out_ << "            if (!" << helper_ << "::same(" << sourcePath(node, before, indices)
                     << ", " << sourcePath(node, after, indices) << "))\n                return true;\n";
            return;
        }
        if (node.type.name == "FixedArray") {
            const auto oldCount = sourcePath(*node.count, before, indices);
            const auto newCount = sourcePath(*node.count, after, indices);
            out_ << "            if (" << oldCount << " != " << newCount << ")\n                return true;\n";
            if (*node.type.fixedExtent == 0)
                return;
            const auto index = temporary("compare_index");
            indices.emplace(&node, index);
            out_ << "            for (std::size_t " << index << " = 0; " << index
                 << " < static_cast<std::size_t>(" << newCount << "); ++" << index << ") {\n";
            if (node.element) {
                differences(*node.element, before, after, std::move(indices));
            } else {
                out_ << "                if (!" << helper_ << "::same(" << sourcePath(node, before, indices)
                     << ".at(" << index << "), " << sourcePath(node, after, indices) << ".at(" << index
                     << ")))\n                    return true;\n";
            }
            out_ << "            }\n";
            return;
        }
        for (const auto& field : node.fields)
            differences(*field, before, after, indices);
    }

    void scalarHelpers()
    {
        out_ << R"CPP(template<class Sequence>
bool containsAddress(const Sequence& values, std::uintptr_t address)
{
    if constexpr (requires { values.data(); }) {
        const auto first = reinterpret_cast<std::uintptr_t>(values.data());
        return (address - first) / sizeof(*values.data()) < values.size();
    }
    return false;
}

template<class T, bool IsEnum = std::is_enum_v<T>>
struct IntegerStorage { using Type = T; };
template<class T>
struct IntegerStorage<T, true> { using Type = std::underlying_type_t<T>; };

template<class Value>
bool same(const Value& first, const Value& second)
{
    if constexpr (std::is_same_v<Value, float>)
        return std::bit_cast<std::uint32_t>(first) == std::bit_cast<std::uint32_t>(second);
    else if constexpr (std::is_same_v<Value, double>)
        return std::bit_cast<std::uint64_t>(first) == std::bit_cast<std::uint64_t>(second);
    else
        return first == second;
}

template<class Destination, class Origin>
Destination scalar(const Origin& value)
{
    using To = std::remove_cvref_t<Destination>;
    using From = std::remove_cvref_t<Origin>;
    if constexpr (std::is_same_v<To, bool> || std::is_same_v<From, bool>) {
        static_assert(std::is_same_v<To, From>, "value context bool requires exact storage");
        return value;
    } else if constexpr (std::is_floating_point_v<To> || std::is_floating_point_v<From>) {
        static_assert(std::is_floating_point_v<To> && std::is_floating_point_v<From> && sizeof(From) <= sizeof(To),
            "value context floating conversion must be lossless");
        return static_cast<To>(value);
    } else {
        static_assert((std::is_integral_v<To> || std::is_enum_v<To>) &&
            (std::is_integral_v<From> || std::is_enum_v<From>), "value context requires numeric storage");
        using StoredTo = typename IntegerStorage<To>::Type;
        using StoredFrom = typename IntegerStorage<From>::Type;
        const auto raw = static_cast<StoredFrom>(value);
        // std::in_range excludes character types, including plain char enum storage.
        using ComparedTo = std::conditional_t<std::is_signed_v<StoredTo>, std::intmax_t, std::uintmax_t>;
        using ComparedFrom = std::conditional_t<std::is_signed_v<StoredFrom>, std::intmax_t, std::uintmax_t>;
        const auto number = static_cast<ComparedFrom>(raw);
        if (std::cmp_less(number, static_cast<ComparedTo>(std::numeric_limits<StoredTo>::lowest())) ||
            std::cmp_greater(number, static_cast<ComparedTo>(std::numeric_limits<StoredTo>::max())))
            throw pipelang::model::ExecutionFailure("value context integer conversion outside native range");
        return static_cast<To>(raw);
    }
}

// The fallback stages the entire context if a sequence changes shape or
// the operation modifies more scalar fields than fit here.
class ScalarUpdates {
    struct Update {
        void* destination;
        std::array<std::byte, sizeof(std::uint64_t)> bytes;
        std::size_t length;
    };

public:
    template<class Target, class Origin>
    bool stage(Target& target, Origin value)
    {
        static_assert(std::is_arithmetic_v<Target> || std::is_enum_v<Target>);
        static_assert(sizeof(Target) <= sizeof(std::uint64_t));
        if (count_ == updates_.size())
            return false;
        const Target converted = scalar<Target>(value);
        auto& update = updates_[count_++];
        update.destination = &target;
        update.length = sizeof(Target);
        std::memcpy(update.bytes.data(), &converted, sizeof(Target));
        return true;
    }

    void publish() const noexcept
    {
        for (std::size_t index = 0; index < count_; ++index) {
            const auto& update = updates_[index];
            std::memcpy(update.destination, update.bytes.data(), update.length);
        }
    }

private:
    std::array<Update, 8> updates_;
    std::size_t count_ = 0;
};
)CPP";
    }

    const Program& program_;
    const Declaration& model_;
    const Json& mapping_;
    std::ostringstream out_;
    std::string nativeClass_;
    std::string modelNamespace_;
    std::string modelType_;
    std::string errorMember_;
    std::string message_;
    std::string contextParameter_;
    std::string helper_;
    std::size_t steps_ = 65536;
    std::size_t next_ = 0;
    std::size_t mappingNodes_ = 0;
    bool calculation_ = false;
};
}

std::string emitCppValueContext(const Program& program, const Declaration& model, const Json& mapping)
{
    return ValueContextEmitter(program, model, mapping).generate();
}
}
