// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "CppContract.hpp"
#include "CppServiceModel.hpp"

#include <set>
#include <sstream>

namespace pipelang::models::native_ir {

/// Construct owned native values from checked snapshot records. The caller
/// retains its previous collection until every row has been converted.
class SnapshotCollection {
    using Json = tools::Json;

public:
    SnapshotCollection(const Program& program, const Json& bindings)
        : program_(program), bindings_(bindings) {}

    void headers(std::ostream& output) const
    {
        tools::require(bindings_.is_object() && !bindings_.empty() && bindings_.size() <= 32,
            "invalid snapshot collection count");
        for (const auto& binding : bindings_) {
            tools::exactObject(binding, {"header", "type", "rows", "limit", "arguments"}, {},
                "snapshot collection");
            output << "#include <" << contract::headerPath(binding.at("header")) << ">\n";
        }
    }

    template<class Project>
    void emit(std::ostringstream& out, const Declaration& receiver,
        const std::set<std::string>& selected, Project project) const
    {
        for (const auto& [method, binding] : bindings_.items()) {
            tools::require(selected.contains(method), "collection requires a selected publication method");
            const auto& result = service::lookup(program_, receiver, method).result.arguments.at(0);
            const auto rows = contract::identifier(binding.at("rows"));
            const auto& list = field(service::findType(program_, result.name), rows);
            tools::require(list.name == "List" && list.arguments.size() == 1,
                "collection requires a list of records");
            const auto& row = service::findType(program_, list.arguments.front().name);
            tools::require(row.kind == "Record", "collection requires record elements");
            const auto& limit = binding.at("limit");
            tools::require(limit.is_number_integer() && limit > 0 && limit <= 4096,
                "collection limit must be an integer from 1 through 4096");
            const auto& arguments = binding.at("arguments");
            tools::require(arguments.is_array() && !arguments.empty() && arguments.size() <= 16,
                "invalid collection argument count");
            const auto type = contract::qualified(binding.at("type"));
            out << "    static pipelang::model::InvocationResult collect_" << method
                << "(const " << project(result) << "& value, std::vector<::" << type << ">& destination)\n"
                << "    {\n        using Result = pipelang::model::InvocationResult;\n"
                << "        const auto& rows = value.field_" << rows << ";\n"
                << "        if (rows.size() > " << limit.dump() << ")\n"
                << "            return Result::Failure(\"snapshot collection exceeds its limit\");\n"
                << "        std::vector<::" << type << "> staged;\n"
                << "        staged.reserve(rows.size());\n"
                << "        for (const auto& row : rows) {\n";
            std::string parameters;
            std::size_t index = 0;
            for (const auto& argument : arguments) {
                if (!parameters.empty())
                    parameters += ", ";
                if (argument.is_string()) {
                    const auto name = contract::identifier(argument);
                    const auto& source = field(row, name);
                    tools::require(source.name == "bool" || source.name == "string",
                        "direct collection argument requires bool or string");
                    parameters += "row.field_" + name;
                } else {
                    const auto local = "argument_" + std::to_string(index++);
                    construct(out, row, argument, local);
                    parameters += "std::move(" + local + ")";
                }
            }
            out << "            staged.emplace_back(" << parameters << ");\n"
                << "        }\n        destination.swap(staged);\n"
                << "        return Result::Success();\n    }\n\n";
        }
    }

private:
    static const Type& field(const Declaration& record, const std::string& name)
    {
        const auto found = std::ranges::find(record.fields, name, &Field::name);
        tools::require(record.kind == "Record" && found != record.fields.end(),
            "unknown snapshot collection field " + name);
        return found->type;
    }

    void construct(std::ostringstream& out, const Declaration& row, const Json& argument,
        const std::string& local) const
    {
        tools::exactObject(argument, {"type", "members"}, {"record", "bits"}, "collection argument");
        const auto* source = &row;
        std::string access = "row";
        if (argument.contains("record")) {
            const auto record = contract::identifier(argument.at("record"));
            source = &service::findType(program_, field(row, record).name);
            access += ".field_" + record;
        }
        const auto& members = argument.at("members");
        tools::require(members.is_object() && !members.empty() && members.size() <= 128,
            "invalid collection member count");
        std::set<std::string> bits;
        if (argument.contains("bits")) {
            const auto& preserved = argument.at("bits");
            tools::require(preserved.is_array() && preserved.size() <= members.size(),
                "invalid collection bits count");
            for (const auto& item : preserved) {
                const auto key = contract::identifier(item);
                tools::require(members.contains(key) && bits.insert(key).second,
                    "expected a unique mapped bit field");
            }
        }
        out << "            ::" << contract::qualified(argument.at("type")) << " " << local << "{};\n";
        std::set<std::string> targets;
        for (const auto& [key, mapping] : members.items()) {
            const auto target = contract::memberPath(mapping);
            for (const auto& prior : targets)
                tools::require(prior != target && !prior.starts_with(target + ".") && !target.starts_with(prior + "."),
                    "overlapping collection members");
            targets.insert(target);
            const auto fieldName = contract::identifier(key);
            const auto& type = field(*source, fieldName);
            assign(out, type, access + ".field_" + key, local + "." + target, bits.contains(key));
            tools::require(out.tellp() <= (4U << 20), "snapshot collection exceeds 4 MiB");
        }
    }

    void assign(std::ostream& out, const Type& type, const std::string& value,
        const std::string& slot, bool bits) const
    {
        out << "            {\n                using Target = decltype(" << slot << ");\n";
        if (bits) {
            tools::require(type.name == "int", "bit preservation requires an int field");
            out << "                static_assert(std::is_same_v<Target, std::uint64_t>);\n"
                << "                " << slot << " = std::bit_cast<Target>(" << value << ");\n";
        } else if (type.name == "int" || type.name == "uint32") {
            out << "                const auto fits = []<class T>(T*, auto number) {\n"
                << "                    if constexpr (std::is_enum_v<T>)\n"
                << "                        return std::in_range<std::underlying_type_t<T>>(number);\n"
                << "                    else\n                        return std::in_range<T>(number);\n"
                << "                };\n"
                << "                if (!fits(&" << slot << ", " << value << "))\n"
                << "                    return Result::Failure(\"snapshot collection integer outside storage range\");\n"
                << "                " << slot << " = static_cast<Target>(" << value << ");\n";
        } else if (type.name == "bool" || type.name == "string" || type.name == "float32" || type.name == "float") {
            out << "                static_assert(std::is_same_v<Target, decltype(" << value << ")>);\n"
                << "                " << slot << " = " << value << ";\n";
        } else {
            const auto& enumeration = service::findType(program_, type.name);
            tools::require(enumeration.kind == "Enum", "collection requires scalar or enum members");
            out << "                static_assert(std::is_enum_v<Target>);\n"
                << "                switch (" << value << ") {\n";
            for (const auto& item : enumeration.values) {
                const auto name = contract::identifier(item);
                out << "                case decltype(" << value << ")::member_" << name << ":\n"
                    << "                    " << slot << " = Target::" << name << ";\n"
                    << "                    break;\n";
            }
            out << "                default:\n"
                << "                    return Result::Failure(\"unknown snapshot collection enum value\");\n"
                << "                }\n";
        }
        out << "            }\n";
    }

    const Program& program_;
    const Json& bindings_;
};

}
