// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CppOwner.hpp"
#include "CppContract.hpp"
#include "CppService.hpp"
#include "CppJob.hpp"
#include "CppSession.hpp"
#include "CppSnapshot.hpp"
#include "CppFactory.hpp"
#include "CppScalarMethod.hpp"
#include "CppValueContext.hpp"
#include "CppCheckedFunction.hpp"
#include "CppStaticModelFunction.hpp"
#include "../NativeNumericExports.hpp"
#include "../InlineArrayFields.hpp"

#include <algorithm>
#include <sstream>

namespace pipelang::models::native_ir {
namespace {

using tools::Json;
using tools::require;

using contract::identifier;
using contract::qualified;
using contract::quotedMessage;

std::string scope(const Declaration& declaration)
{
    std::string value;
    for (const char part : declaration.sourceName)
        value += part == '.' ? "::" : std::string(1, part);
    return qualified(value);
}

const Declaration& selectOwner(const Program& program, const std::string& entry)
{
    for (const auto& item : program.declarations) {
        if (!item.generatedObjectFacet && item.modelExported && item.kind == "Class" &&
            item.sourceName == entry && item.baseClass.empty() &&
            item.interfaces.empty() && item.typeParameters.empty())
            return item;
    }
    throw std::runtime_error("C++ owner requires a concrete exported model: " + entry);
}

struct Member {
    std::string source;
    std::string target;
    std::string type;
    std::string half;
};

class Emitter final {
public:
    Emitter(const Program& program, const Declaration& owner, const Json& mapping)
        : program_(program), owner_(owner), mapping_(mapping), record_(mapping.at("record")),
          thread_(mapping.at("thread")), name_(identifier(mapping.at("class"))),
          snapshot_(identifier(record_.at("member"))), threadField_(identifier(thread_.at("field"))),
          status_(qualified(mapping.at("status"))), result_(qualified(mapping.at("result"))),
          projection_("pl_owner_" + name_) {}

    std::string generate()
    {
        tools::exactObject(mapping_, {"protocol", "header", "namespace", "class", "thread", "status",
            "result", "unit", "record", "arrays", "errors", "methods"}, {}, "C++ owner");
        require(mapping_.at("protocol") == "pipelang.cpp-owner.v1" &&
            (mapping_.at("unit") == "value" || mapping_.at("unit") == "void"), "invalid C++ owner protocol or unit");
        tools::exactObject(thread_, {"field", "message"}, {"code", "query", "guard"}, "owner thread");
        tools::exactObject(record_, {"field", "member", "type", "members"}, {"reader", "constructor"}, "owner record");
        const auto header = contract::headerPath(mapping_.at("header"));
        checkFields();
        auto numeric = generateNumericHeader(program_, projection_);
        if (const auto pragma = numeric.find("#pragma once\n"); pragma != std::string::npos)
            numeric.erase(pragma, sizeof("#pragma once\n") - 1);
        output_ << "// Generated from a checked PipeLang owner.\n#include <" << header << ">\n"
                << "#include <optional>\n#include <thread>\n#include <type_traits>\n#include <utility>\n"
                << "#include <stdexcept>\n" << numeric
                << "\nnamespace " << qualified(mapping_.at("namespace")) << " {\n";
        constructor();
        const auto& methods = mapping_.at("methods");
        require(methods.is_array() && !methods.empty() && methods.size() <= 128, "invalid owner method count");
        for (const auto& binding : methods) {
            method(binding);
            require(output_.tellp() <= (4U << 20), "owner projection exceeds 4 MiB");
        }
        output_ << "}\n";
        return output_.str();
    }

private:
    const Declaration& declaration(const std::string& name) const
    {
        for (const auto& item : program_.declarations) {
            if (item.name == name)
                return item;
        }
        throw std::runtime_error("unknown projected type " + name);
    }

    void fields(const Declaration& type, const std::string& path)
    {
        require(type.kind == "Record", "owner storage requires a record");
        for (const auto& field : type.fields) {
            const auto key = path + identifier(field.name);
            const auto& kind = field.type.name;
            require(!field.initializer, "nonzero record defaults require a separate projection");
            if (kind != "int" && kind != "uint32" && kind != "bool" && kind != "float32") {
                fields(declaration(kind), key + ".");
                continue;
            }
            const auto target = tools::text(record_.at("members").at(key), "record member");
            const auto dot = target.find('.');
            const auto half = dot == std::string::npos ? "" : target.substr(dot + 1);
            require(dot == std::string::npos || (kind == "uint32" && (half == "low" || half == "high")),
                "invalid packed member");
            members_.push_back({key, identifier(target.substr(0, dot)), kind, half});
        }
    }

    void checkFields()
    {
        const auto& arrays = mapping_.at("arrays");
        const auto& recordName = record_.at("field").get_ref<const std::string&>();
        require(arrays.is_object() && record_.at("members").is_object() && mapping_.at("errors").is_object(),
            "expected object mappings for owner fields and errors");
        std::set<std::string> storage{threadField_, snapshot_};
        require(storage.size() == 2, "owner thread and record storage overlap");
        InlineArrayFields inlineArrays(owner_);
        const auto constructor = std::ranges::find(owner_.methods, true, &Method::constructor);
        require(constructor != owner_.methods.end() && constructor->fieldInitializers.size() == owner_.fields.size(),
            "expected complete checked field initializers");
        for (std::size_t index = 0; index < owner_.fields.size(); ++index) {
            const auto& field = owner_.fields[index];
            const auto& init = constructor->fieldInitializers.at(index);
            require(!field.visible && init, "owner fields must be private and initialized");
            if (field.name == recordName) {
                require(init->kind == "named_construct" && init->children.empty(), "expected zero record construction");
                const auto& type = declaration(field.type.name);
                sourceRecord_ = projection_ + "::numeric_header::source::" + scope(type);
                recordField_ = field.name;
                fields(type, "");
                continue;
            }
            const Type integer{"int", {}};
            const Type integerArray{"Array", {integer}};
            require(field.type == integerArray && init->children.size() == 3 &&
                init->resolution == "collection_construct" && init->children.at(1)->kind == "integer" &&
                init->children.at(2)->kind == "integer" && init->children.at(2)->text == "0",
                "owner arrays require a constant extent and zero initializer");
            const auto extent = inlineArrays.select(field);
            require(extent > 0, "owner array escaped or exceeded the inline storage limit");
            const auto member = identifier(arrays.at(field.name));
            require(storage.insert(member).second, "duplicate owner storage");
            arrays_.emplace(field.name, std::pair{member, extent});
        }
        require(!members_.empty() && members_.size() == record_.at("members").size() &&
            arrays_.size() == arrays.size(), "incomplete or excess owner fields");
        std::map<std::string, std::set<std::string>> parts;
        for (const auto& member : members_)
            parts[member.target].insert(member.half);
        std::size_t count = 0;
        for (const auto& [name, halves] : parts) {
            require(halves == std::set<std::string>{""} || halves == std::set<std::string>{"low", "high"},
                "a packed owner field requires two distinct halves");
            count += halves.size();
        }
        require(count == members_.size(), "overlapping owner record fields");
        for (const auto& method : owner_.methods) {
            if (method.constructor)
                require(method.parameters.empty() && method.body.empty() && !method.baseConstructor,
                    "cannot bypass an authored constructor");
        }
    }

    std::string failure(const std::string& type, const Json& error) const
    {
        const auto code = error.contains("code") ? qualified(error.at("code")) + ", " : "";
        return type + "::Failure(" + code + quotedMessage(error.at("message")) + ")";
    }

    std::string unit(const std::string& type) const
    {
        return type + (mapping_.at("unit") == "void" ? "::Success()" : "::Success({})");
    }

    void readRecord()
    {
        output_ << "    " << sourceRecord_ << " pl_record{};\n";
        for (const auto& field : members_) {
            auto read = "this->" + snapshot_ + "." + field.target;
            if (field.type == "int")
                read = "std::bit_cast<std::int64_t>(" + read + ")";
            if (!field.half.empty())
                read = "static_cast<std::uint32_t>(" + read + (field.half == "high" ? " >> 32)" : ")");
            output_ << "    pl_record." << field.source << " = " << read << ";\n";
        }
    }

    void constructor()
    {
        output_ << name_ << "::" << name_ << "() : " << threadField_ << "(std::this_thread::get_id())";
        for (const auto& field : owner_.fields) {
            if (field.name != recordField_) {
                output_ << ", " << arrays_.at(field.name).first << "{}";
                continue;
            }
            output_ << ", " << snapshot_ << "{";
            const auto arity = record_.value("constructor", 0U);
            require(arity <= members_.size(), "invalid zero constructor arity");
            for (unsigned i = 0; i < arity; ++i)
                output_ << (i ? ", " : "") << "{}";
            output_ << "}";
        }
        output_ << "\n{\n";
        for (const auto& [name, storage] : arrays_)
            output_ << "    static_assert(std::tuple_size_v<decltype(" << storage.first << ")> == "
                    << storage.second << ");\n";
        output_ << "}\n";
        const auto check = "this->" + threadField_ + " == std::this_thread::get_id()";
        if (thread_.contains("query"))
            output_ << "bool " << name_ << "::" << identifier(thread_.at("query"))
                    << "() const noexcept\n{\n    return " << check << ";\n}\n";
        if (thread_.contains("guard"))
            output_ << status_ << " " << name_ << "::" << identifier(thread_.at("guard"))
                    << "() const\n{\n    if (" << check << ")\n        return " << unit(status_)
                    << ";\n    return " << failure(status_, thread_) << ";\n}\n";
        if (record_.contains("reader")) {
            output_ << "auto " << name_ << "::" << identifier(record_.at("reader")) << "() const noexcept\n{\n";
            readRecord();
            output_ << "    return pl_record;\n}\n";
        }
    }

    std::string expression(const Expr& node)
    {
        const auto& args = node->children;
        if (node->kind == "integer")
            return "std::int64_t{" + node->text + "}";
        if (node->kind == "boolean")
            return node->text;
        if (node->kind == "text")
            return quotedMessage(node->text);
        if (node->kind == "name" || node->kind == "model_member") {
            if (node->resolution == "local")
                return "pl_arg_" + identifier(node->text);
            if (node->resolution == "field" || node->resolution == "object_field") {
                if (node->text == recordField_) {
                    readsRecord_ = true;
                    return "pl_record";
                }
                if (arrays_.contains(node->text)) {
                    readsArrays_.insert(node->text);
                    return "pl_array_" + identifier(node->text);
                }
            }
        }
        if (node->kind == "unary" && node->text == "!")
            return "!(" + expression(args.at(0)) + ")";
        if (node->kind == "binary" && (node->text == "==" || node->text == "!=" || node->text == "<"))
            return "(" + expression(args.at(0)) + " " + node->text + " " + expression(args.at(1)) + ")";
        if (node->kind == "member") {
            if (node->resolution == "enum")
                return projection_ + "::numeric_header::source::" + scope(declaration(node->type.name)) +
                    "::" + identifier(node->text);
            const auto receiver = expression(args.at(0));
            if (node->resolution == "record")
                return receiver + "." + identifier(node->text);
            if (node->resolution == "result") {
                static const std::map<std::string, std::string> names{
                    {"IsSuccess", "is_success"}, {"IsCancelled", "is_cancelled"}, {"IsFailure", "is_failure"},
                    {"Value", "value"}, {"Error", "error"}};
                return receiver + "." + names.at(node->text) + "()";
            }
        }
        if (node->kind == "call" && node->resolution == "collection_read_at") {
            const auto& array = args.at(0)->children.at(0);
            require(arrays_.contains(array->text), "expected an inline array");
            return "static_cast<std::int64_t>(" + expression(array) + ".at(" + expression(args.at(1)) + "))";
        }
        if (node->kind == "call" && node->resolution == "qualified_pure") {
            const auto& owner = declaration(node->owner);
            const auto selected = std::ranges::find(owner.methods, node->callable, &Method::identity);
            require(selected != owner.methods.end() && NativeNumericExports::admitsHeader(program_, owner, *selected),
                "owner transition requires a checked numeric header export");
            auto call = projection_ + "::numeric_header::native_numeric::" + scope(owner) + "::" +
                identifier(args.at(0)->text) + "(";
            for (std::size_t index = 1; index < args.size(); ++index) {
                if (index > 1)
                    call += ", ";
                call += expression(args[index]);
            }
            return call + ")";
        }
        throw Diagnostic("unsupported fixed owner expression " + node->kind + "/" + node->resolution, node->offset);
    }

    void publish(const std::string& indent)
    {
        if (writesRecord_) {
            output_ << indent << "auto pl_snapshot = this->" << snapshot_ << ";\n";
            for (const auto& field : members_) {
                if (field.half == "high")
                    continue;
                const auto target = "pl_snapshot." + field.target;
                auto value = "pl_record." + field.source;
                if (field.half == "low") {
                    const auto upper = std::ranges::find_if(members_, [&](const Member& item) {
                        return item.target == field.target && item.half == "high";
                    });
                    value += " | (static_cast<std::uint64_t>(pl_record." + upper->source + ") << 32)";
                } else if (field.type == "int") {
                    value = "std::bit_cast<decltype(" + target + ")>(" + value + ")";
                } else if (field.type == "uint32") {
                    narrows_ = true;
                    value = "pl_narrow.template operator()<decltype(" + target + ")>(" + value + ")";
                }
                output_ << indent << target << " = " << value << ";\n";
            }
            output_ << indent << "this->" << snapshot_ << " = pl_snapshot;\n";
        }
        for (const auto& name : writesArrays_) {
            if (singleStores_.contains(name))
                output_ << indent << "pl_slot_" << name << " = pl_value_" << name << ";\n";
            else
                output_ << indent << "this->" << arrays_.at(name).first << " = pl_array_" << name << ";\n";
        }
    }

    void finish(const Expr& value, const std::string& indent)
    {
        std::string success = unit("pl_result");
        if (value && value->resolution == "result_construct") {
            const auto& arguments = value->children;
            const auto action = arguments.at(0)->text;
            if (action != "Success") {
                require(arguments.size() == 2 && arguments.at(1)->kind == "text", "expected literal owner diagnostic");
                output_ << indent << "return pl_result::" << identifier(action) << "("
                        << expression(arguments.at(1)) << ");\n";
                return;
            }
            if (arguments.size() == 2) {
                const auto& argument = arguments[1];
                std::string payload;
                if (argument->convertTo.name != "Optional") {
                    payload = expression(argument);
                } else if (argument->kind == "null") {
                    payload = "pipelang::model::Optional<std::int64_t>::None()";
                } else {
                    payload = "pipelang::model::Optional<std::int64_t>::Some(" + expression(argument) + ")";
                }
                if (statusOnly_) {
                    // Keep checked reads and their failures before publishing staged writes.
                    output_ << indent << "static_cast<void>(" << payload << ");\n";
                } else if (!optional_.empty()) {
                    output_ << indent << "const auto pl_optional = " << payload << ";\n"
                            << indent << "std::optional<" << optional_ << "> pl_payload;\n"
                            << indent << "if (pl_optional.has_value())\n"
                            << indent << "    pl_payload = pl_narrow.template operator()<" << optional_
                            << ">(pl_optional.value());\n";
                    success = "pl_result::Success(pl_payload)";
                } else {
                    success = "pl_result::Success(" + payload + ")";
                }
            }
        } else if (value) {
            const bool field = value->kind == "name" && value->resolution == "field";
            const bool member = value->kind == "model_member" && value->resolution == "field";
            require((field || member) && value->text == recordField_ && !writesRecord_, "expected a read-only owner snapshot");
            success = "pl_result::Success(this->" + snapshot_ + ")";
        }
        output_ << indent << "auto pl_success = " << success << ";\n";
        publish(indent);
        output_ << indent << "return pl_success;\n";
    }

    void propagate(const Expr& call, const std::string& indent)
    {
        const auto& error = declaration(call->type.arguments.at(1).name);
        require(error.kind == "Enum", "owner propagation requires an enum error");
        output_ << indent << "const auto pl_change = " << expression(call) << ";\n"
                << indent << "if (!pl_change.is_success()) {\n";
        for (const auto& [name, detail] : mapping_.at("errors").items()) {
            require(std::ranges::find(error.values, name) != error.values.end(), "unknown owner error " + name);
            tools::exactObject(detail, {"message"}, {"code"}, "owner error");
            output_ << indent << "    if (pl_change.error() == " << projection_
                    << "::numeric_header::source::" << scope(error) << "::" << identifier(name) << " && ";
            if (detail.contains("code"))
                output_ << "pl_change.is_failure())\n" << indent << "        return " << failure("pl_result", detail) << ";\n";
            else
                output_ << "pl_change.is_cancelled())\n" << indent << "        return pl_result::Cancelled("
                        << quotedMessage(detail.at("message")) << ");\n";
        }
        output_ << indent << "    throw std::logic_error(\"unmapped owner transition outcome\");\n"
                << indent << "}\n" << indent << "pl_record = pl_change.value();\n";
    }

    // Only an exhaustive zero fill is admitted. Never substitute a fill for
    // a partial range, an early exit, a changed index or a different target.
    void clearArray(const Statement& loop, const std::string& indent)
    {
        require(loop.initialization.size() == 1 && loop.iteration.size() == 1 && loop.body.size() == 1 &&
            loop.expression && loop.expression->kind == "binary" && loop.expression->text == "<", "expected a full array loop");
        const auto& start = loop.initialization.front();
        const auto& step = loop.iteration.front();
        const auto& body = loop.body.front();
        const auto& limit = loop.expression->children.at(1);
        const auto index = [&](const Expr& value) {
            return value && value->kind == "name" && value->resolution == "local" && value->text == start.name;
        };
        const auto number = [](const Expr& value, const char* spelling) {
            return value && value->kind == "integer" && value->text == spelling;
        };
        require(start.kind == "local" && number(start.expression, "0") && index(loop.expression->children.at(0)) &&
            limit->kind == "member" && limit->text == "Length" && step.kind == "assign" && index(step.target) &&
            step.expression->kind == "binary" && step.expression->text == "+" && index(step.expression->children.at(0)) &&
            number(step.expression->children.at(1), "1") && body.kind == "expression" &&
            body.expression->resolution == "collection_mutate_set", "expected a unit-step array clear");
        const auto& args = body.expression->children;
        const auto& array = args.at(0)->children.at(0);
        require(arrays_.contains(array->text) && expression(array) == expression(limit->children.at(0)) &&
            index(args.at(1)) && number(args.at(2), "0"), "expected an exact zero fill");
        writesArrays_.insert(array->text);
        output_ << indent << expression(array) << ".fill({});\n";
    }

    // A single unconditional update after the final read needs only a
    // checked slot and a pending value. Do not copy a whole bounded buffer
    // per event. Branches and subsequent reads use the full staging copy.
    static bool mentions(const Expr& node, const std::string& field)
    {
        if (!node)
            return false;
        if (node->resolution == "field" && node->text == field)
            return true;
        return std::ranges::any_of(node->children, [&](const Expr& child) {
            return mentions(child, field);
        });
    }

    static bool mentions(const std::vector<Statement>& statements, const std::string& field)
    {
        for (const auto& statement : statements) {
            if (mentions(statement.expression, field) || mentions(statement.target, field) ||
                mentions(statement.body, field) || mentions(statement.alternative, field) ||
                mentions(statement.iteration, field) || mentions(statement.initialization, field))
                return true;
        }
        return false;
    }

    void selectStores(const std::vector<Statement>& statements)
    {
        singleStores_.clear();
        for (const auto& [field, storage] : arrays_) {
            bool selected = false;
            for (const auto& statement : statements) {
                if (mentions(statement.body, field) || mentions(statement.alternative, field) ||
                    mentions(statement.iteration, field) || mentions(statement.initialization, field) ||
                    mentions(statement.target, field)) {
                    selected = false;
                    break;
                }
                const auto& node = statement.expression;
                if (!mentions(node, field))
                    continue;
                if (selected) {
                    selected = false;
                    break;
                }
                selected = statement.kind == "expression" && node->resolution == "collection_mutate_set" &&
                    node->children.at(0)->children.at(0)->text == field;
            }
            if (selected)
                singleStores_.insert(field);
        }
    }

    void statements(const std::vector<Statement>& body, const std::string& indent)
    {
        for (const auto& statement : body) {
            const auto& node = statement.expression;
            if (statement.kind == "local") {
                output_ << indent << "const auto pl_arg_" << identifier(statement.name) << " = "
                        << expression(node) << ";\n";
            } else if (statement.kind == "if") {
                output_ << indent << "if (" << expression(node) << ") {\n";
                statements(statement.body, indent + "    ");
                if (!statement.alternative.empty()) {
                    output_ << indent << "} else {\n";
                    statements(statement.alternative, indent + "    ");
                }
                output_ << indent << "}\n";
            } else if (statement.kind == "return") {
                finish(node, indent);
            } else if (statement.kind == "for") {
                clearArray(statement, indent);
            } else if (statement.kind == "assign" && expression(statement.target) == "pl_record") {
                writesRecord_ = true;
                if (node->kind == "propagate") {
                    output_ << indent << "{\n";
                    propagate(node->children.at(0), indent + "    ");
                    output_ << indent << "}\n";
                } else {
                    output_ << indent << "pl_record = " << expression(node) << ";\n";
                }
            } else if (statement.kind == "expression" && node->resolution == "collection_mutate_set") {
                const auto& args = node->children;
                const auto& array = args.at(0)->children.at(0);
                require(arrays_.contains(array->text), "mutation requires an inline owner array");
                writesArrays_.insert(array->text);
                narrows_ = true;
                const auto name = identifier(array->text);
                const auto valueType = "typename decltype(this->" + arrays_.at(name).first + ")::value_type";
                if (singleStores_.contains(name)) {
                    output_ << indent << "auto& pl_slot_" << name << " = this->" << arrays_.at(name).first
                            << ".at(" << expression(args.at(1)) << ");\n"
                            << indent << "const auto pl_value_" << name << " = ";
                } else {
                    output_ << indent << expression(array) << ".at(" << expression(args.at(1)) << ") = ";
                }
                output_ << "pl_narrow.template operator()<" << valueType << ">(" << expression(args.at(2)) << ");\n";
            } else {
                throw Diagnostic("unsupported fixed owner statement " + statement.kind, statement.offset);
            }
        }
    }

    void method(const Json& binding)
    {
        tools::exactObject(binding, {"source", "name", "parameters"}, {"optional", "const", "statusOnly"}, "owner method");
        const auto source = identifier(binding.at("source"));
        const auto match = [&](const Method& candidate) {
            return candidate.visible && !candidate.constructor && !candidate.staticMethod &&
                !candidate.asynchronous && !candidate.virtualMethod &&
                (candidate.sourceName.empty() ? candidate.name : candidate.sourceName) == source;
        };
        require(std::ranges::count_if(owner_.methods, match) == 1, "expected a unique owner method " + source);
        const auto& selected = *std::ranges::find_if(owner_.methods, match);
        const auto& parameters = binding.at("parameters");
        require(parameters.is_array() && parameters.size() == selected.parameters.size(), "owner method arity mismatch");
        const auto& payload = selected.result.name == "Result" ? selected.result.arguments.at(0) : selected.result;
        optional_.clear();
        require(!binding.contains("statusOnly") || binding.at("statusOnly").is_boolean(),
            "owner statusOnly must be Boolean");
        statusOnly_ = binding.value("statusOnly", false);
        auto result = status_;
        if (statusOnly_) {
            require(selected.result.name == "Result" && (payload.name == "bool" ||
                (payload.name == "Optional" && payload.arguments.at(0).name == "int")),
                "status-only owner method requires a supported result payload");
            require(!binding.contains("optional"), "status-only owner method cannot map an optional payload");
        } else if (payload.name == "bool") {
            result = result_ + "<bool>";
        } else if (payload.name == "Optional" && payload.arguments.at(0).name == "int") {
            optional_ = qualified(binding.at("optional"));
            result = result_ + "<std::optional<" + optional_ + ">>";
        } else if (payload.name != "void") {
            require(declaration(payload.name).kind == "Record", "unsupported owner result");
            result = result_ + "<" + qualified(record_.at("type")) + ">";
        }
        const auto readOnly = binding.value("const", false);
        output_ << result << " " << name_ << "::" << identifier(binding.at("name")) << "(";
        std::ostringstream locals;
        bool first = true;
        for (std::size_t i = 0; i < parameters.size(); ++i) {
            const auto& parameter = selected.parameters.at(i);
            const auto argument = identifier(parameter.name);
            if (parameters.at(i).is_boolean()) {
                require(parameter.type.name == "bool", "only Boolean inputs may be bound to Boolean constants");
                locals << "    constexpr bool pl_arg_" << argument << " = " << parameters.at(i).dump() << ";\n";
                continue;
            }
            const auto type = qualified(parameters.at(i));
            require((parameter.type.name == "bool" && type == "bool") ||
                (parameter.type.name == "float32" && type == "float") || parameter.type.name == "int",
                "unsupported owner argument type");
            if (!first)
                output_ << ", ";
            first = false;
            output_ << type << " pl_input_" << argument;
            if (parameter.type.name == "int") {
                locals << "    static_assert((std::is_integral_v<" << type << "> || std::is_enum_v<"
                       << type << ">) && sizeof(" << type << ") <= 4);\n"
                       << "    const auto pl_arg_" << argument << " = static_cast<std::int64_t>(pl_input_"
                       << argument << ");\n";
            } else {
                locals << "    const auto pl_arg_" << argument << " = pl_input_" << argument << ";\n";
            }
        }
        output_ << (readOnly ? ") const\n" : ")\n") << "{\n    using pl_result = " << result << ";\n"
                << "    if (this->" << threadField_ << " != std::this_thread::get_id())\n"
                << "        return " << failure("pl_result", thread_) << ";\n" << locals.str();
        readsRecord_ = false;
        readsArrays_.clear();
        narrows_ = !optional_.empty();
        writesRecord_ = false;
        writesArrays_.clear();
        selectStores(selected.body);
        // Determine exactly which fields the checked body writes before
        // choosing a local staging copy or an immutable reference.
        std::ostringstream body;
        output_.swap(body);
        statements(selected.body, "    ");
        if (selected.result.name == "void" && (selected.body.empty() || selected.body.back().kind != "return"))
            finish({}, "    ");
        output_.swap(body);
        require(!readOnly || (!writesRecord_ && writesArrays_.empty()), "const owner method mutates state");
        const auto code = body.str();
        if (narrows_) {
            output_ << R"CPP(    const auto pl_narrow = []<class Target>(auto input) {
        if constexpr (std::is_enum_v<Target>) {
            if (!std::in_range<std::underlying_type_t<Target>>(input))
                throw std::overflow_error("owner enumeration storage overflow");
        } else if (!std::in_range<Target>(input)) {
            throw std::overflow_error("owner integer storage overflow");
        }
        return static_cast<Target>(input);
    };
)CPP";
        }
        if (readsRecord_)
            readRecord();
        for (const auto& [field, storage] : arrays_) {
            if (readsArrays_.contains(field))
                output_ << (writesArrays_.contains(field) && !singleStores_.contains(field) ? "    auto " : "    const auto& ")
                        << "pl_array_" << field << " = this->" << storage.first << ";\n";
        }
        output_ << code << "}\n";
    }

    const Program& program_;
    const Declaration& owner_;
    const Json& mapping_;
    const Json& record_;
    const Json& thread_;
    const std::string name_;
    const std::string snapshot_;
    const std::string threadField_;
    const std::string status_;
    const std::string result_;
    const std::string projection_;
    std::string sourceRecord_;
    std::string recordField_;
    std::vector<Member> members_;
    std::map<std::string, std::pair<std::string, std::size_t>> arrays_;
    bool statusOnly_ = false;
    bool readsRecord_ = false;
    std::set<std::string> readsArrays_;
    bool narrows_ = false;
    bool writesRecord_ = false;
    std::set<std::string> writesArrays_;
    std::set<std::string> singleStores_;
    std::string optional_;
    std::ostringstream output_;
};

}

std::string emitCppOwner(const CheckedProgram& checked, const std::string& entry, const Json& descriptor)
{
    const auto& program = checked.definition();
    if (descriptor.value("protocol", "") == "pipelang.cpp-scope.v1")
        return emitCppScope(program, entry, descriptor);
    if (descriptor.value("protocol", "") == "pipelang.cpp-job.v1")
        return emitCppJob(program, entry, descriptor);
    if (descriptor.value("protocol", "") == "pipelang.cpp-service.v1")
        return emitCppService(program, entry, descriptor);
    if (descriptor.value("protocol", "") == "pipelang.cpp-session.v1")
        return emitCppSession(program, selectOwner(program, entry), descriptor);
    if (descriptor.value("protocol", "") == "pipelang.cpp-snapshot.v1")
        return emitCppSnapshot(program, entry, descriptor);
    if (descriptor.value("protocol", "") == "pipelang.cpp-factory.v1")
        return emitCppFactory(program, selectOwner(program, entry), descriptor);
    if (descriptor.value("protocol", "") == "pipelang.cpp-scalar-method.v1")
        return emitCppScalarMethod(program, selectOwner(program, entry), descriptor);
    if (descriptor.value("protocol", "") == "pipelang.cpp-value-context.v1" ||
        descriptor.value("protocol", "") == "pipelang.cpp-calculation-context.v1")
        return emitCppValueContext(program, selectOwner(program, entry), descriptor);
    if (descriptor.value("protocol", "") == "pipelang.cpp-static-model-function.v1")
        return emitCppStaticModelFunction(program, selectOwner(program, entry), descriptor);
    if (descriptor.value("protocol", "") == "pipelang.cpp-checked-function.v1")
        return emitCppCheckedFunction(program, selectOwner(program, entry), descriptor);
    return Emitter(program, selectOwner(program, entry), descriptor).generate();
}

}
