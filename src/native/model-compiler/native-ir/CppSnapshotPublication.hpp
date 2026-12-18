// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "CppContract.hpp"
#include "CppServiceModel.hpp"
#include "CppSnapshotCollection.hpp"
#include "CppSnapshotOutcome.hpp"

#include <map>
#include <set>
#include <sstream>

namespace pipelang::models::native_ir {

/// Publish a checked, owned projection into existing thread-bound value
/// storage. All potentially failing conversion precedes any assignment.
class SnapshotPublication {
    using Json = tools::Json;

public:
    SnapshotPublication(const Program& program, const Json& mapping)
        : program_(program), mapping_(mapping) {}

    void headers(std::ostream& output) const
    {
        tools::exactObject(mapping_, {"methods", "owners"}, {"delivery", "collections"}, "snapshot publication");
        const auto& owners = mapping_.at("owners");
        tools::require(owners.is_array() && !owners.empty() && owners.size() <= 8,
            "invalid snapshot publication owner count");
        output << "#include <bit>\n#include <bitset>\n#include <thread>\n"
               << "#include <tuple>\n#include <type_traits>\n#include <utility>\n";
        if (mapping_.contains("collections"))
            SnapshotCollection(program_, mapping_.at("collections")).headers(output);
        if (mapping_.contains("delivery"))
            SnapshotOutcome(program_, mapping_).headers(output);
        std::set<std::string> types;
        for (const auto& owner : owners) {
            tools::exactObject(owner, {"header", "class", "thread", "record", "storage", "members", "arrays"},
                {}, "snapshot publication owner");
            tools::require(types.insert(contract::qualified(owner.at("class"))).second,
                "duplicate snapshot publication owner");
            output << "#include <" << contract::headerPath(owner.at("header")) << ">\n";
        }
    }

    template<class Project>
    void emit(std::ostream& output, const Declaration& receiver, const Json& descriptor, Project project) const
    {
        const auto& methods = mapping_.at("methods");
        tools::require(methods.is_array() && !methods.empty() && methods.size() <= 32,
            "invalid snapshot publication method count");
        std::set<std::string> seen;
        std::ostringstream body;
        for (const auto& item : methods) {
            const auto method = contract::identifier(item);
            tools::require(seen.insert(method).second &&
                (method == descriptor.at("method").get_ref<const std::string&>() || (descriptor.contains("methods") &&
                    std::ranges::find(descriptor.at("methods"), item) != descriptor.at("methods").end())),
                "expected a unique exported publication method");
            const auto& result = service::lookup(program_, receiver, method).result.arguments.at(0);
            if (result.name == "void") {
                tools::require(mapping_.contains("delivery") && mapping_.at("delivery").contains(method),
                    "void publication requires a delivery binding");
                continue;
            }
            const auto& record = service::findType(program_, result.name);
            tools::require(record.kind == "Record", "publication requires a record result");
            body << "    static pipelang::model::InvocationResult publish_" << method
                 << "(const " << project(result) << "& value";
            std::ostringstream staging;
            std::ostringstream commit;
            std::string budget = "0";
            std::size_t index = 0;
            for (const auto& owner : mapping_.at("owners")) {
                const auto name = "owner_" + std::to_string(index++);
                body << ", ::" << contract::qualified(owner.at("class")) << "& " << name;
                stage(staging, commit, budget, record, owner, name);
            }
            body << ")\n    {\n        using Result = pipelang::model::InvocationResult;\n"
                 << staging.str() << "        static_assert(" << budget << " <= 16384);\n"
                 << commit.str() << "        return Result::Success();\n    }\n\n";
        }
        if (mapping_.contains("collections"))
            SnapshotCollection(program_, mapping_.at("collections")).emit(body, receiver, seen, project);
        if (mapping_.contains("delivery"))
            emitDelivery(body, receiver, descriptor, seen);
        output << "class Publication final {\npublic:\n" << body.str() << "};\n\n";
    }

private:
    static const Type& field(const Declaration& record, const std::string& name)
    {
        const auto found = std::ranges::find(record.fields, name, &Field::name);
        tools::require(record.kind == "Record" && found != record.fields.end(),
            "unknown snapshot publication field " + name);
        return found->type;
    }

    void emitDelivery(std::ostream& body, const Declaration& receiver, const Json& descriptor,
        const std::set<std::string>& selected) const
    {
        const auto& options = mapping_.at("delivery");
        tools::require(descriptor.contains("methods") && options.is_object() && !options.empty(),
            "snapshot delivery requires a session and at least one binding");
        for (const auto& [method, binding] : options.items()) {
            tools::exactObject(binding, {"field", "publisher"}, {"result"}, "snapshot delivery");
            const auto publisher = contract::identifier(binding.at("publisher"));
            const auto path = tools::text(binding.at("field"), "applied state path", 256);
            tools::require(selected.contains(method) && selected.contains(publisher),
                "snapshot delivery requires exported publication methods");
            const auto& operation = service::lookup(program_, receiver, method);
            const bool statusOnly = operation.result.arguments.at(0).name == "void";
            const auto& data = service::lookup(program_, receiver, publisher).result.arguments.at(0);
            tools::require(data.name != "void", "delivery publisher must publish a record");
            const auto& error = service::findType(program_, operation.result.arguments.at(1).name);
            const Declaration* record = &error;
            std::string member;
            std::size_t start = 0;
            for (;;) {
                const auto dot = path.find('.', start);
                const auto name = contract::identifier(path.substr(start, dot - start));
                member += ".field_" + name;
                if (dot == std::string::npos)
                    break;
                record = &service::findType(program_, field(*record, name).name);
                start = dot + 1;
            }
            const auto appliedField = path.substr(start);
            const auto& applied = field(*record, appliedField);
            tools::require(applied.name == "Optional" && applied.arguments.size() == 1 &&
                applied.arguments.front() == data, "delivery field must be an optional publisher payload");
            tools::require(operation.parameters.size() == 1 &&
                operation.parameters.front().type.name == "CancellationToken",
                "snapshot delivery requires one cancellation token");

            const auto reply = method == descriptor.at("method").get_ref<const std::string&>() ? "Snapshot" : "Result_" + method;
            body << "    struct Delivery_" << method << " {\n"
                 << "        std::optional<" << reply << "> response;\n"
                 << "        pipelang::model::InvocationResult publication;\n"
                 << "    };\n\n"
                 << "    static Delivery_" << method << " call_" << method << "(Session& session";
            std::string arguments;
            std::ostringstream admission;
            std::size_t index = 0;
            for (const auto& owner : mapping_.at("owners")) {
                const auto name = "owner_" + std::to_string(index++);
                body << ", ::" << contract::qualified(owner.at("class")) << "& " << name;
                arguments += ", " + name;
                admission << "        if (" << name << "." << contract::identifier(owner.at("thread"))
                          << " != std::this_thread::get_id())\n"
                          << "            return {std::nullopt, Result::Failure(\"snapshot delivery requires its owning thread\")};\n";
            }
            body << ", pipelang::model::CancellationToken token)\n    {\n"
                 << "        using Result = pipelang::model::InvocationResult;\n"
                 << admission.str()
                 << "        auto response = session.call_" << method << "(token);\n"
                 << "        auto publication = Result::Success();\n";
            if (!statusOnly) {
                body << "        if (response.outcome == Outcome::Success)\n"
                     << "            publication = publish_" << method << "(std::get<0>(response.payload)"
                     << arguments << ");\n";
            }
            body << "        if (response.outcome != Outcome::Success) {\n"
                 << "            const auto& applied = std::get<1>(response.payload)" << member << ";\n"
                 << "            if (applied)\n"
                 << "                publication = publish_" << publisher << "(*applied" << arguments << ");\n"
                 << "        }\n"
                 << "        return {std::move(response), std::move(publication)};\n"
                 << "    }\n\n";
            if (binding.contains("result"))
                SnapshotOutcome(program_, mapping_).emit(body, method, error, statusOnly, field);
        }
    }

    struct Scalar {
        std::string access;
        std::string type;
    };

    Scalar scalar(const Declaration& record, const std::string& path, std::string access) const
    {
        const auto* current = &record;
        std::size_t start = 0;
        for (;;) {
            const auto end = path.find('.', start);
            const auto name = contract::identifier(path.substr(start, end - start));
            access += ".field_" + name;
            const auto& type = field(*current, name);
            if (end == std::string::npos) {
                tools::require(type.name == "int" || type.name == "uint32" || type.name == "bool" ||
                    type.name == "float32", "expected a numeric publication field");
                return {access, type.name};
            }
            current = &service::findType(program_, type.name);
            start = end + 1;
        }
    }

    void stage(std::ostream& out, std::ostream& commit, std::string& budget,
        const Declaration& source, const Json& owner, const std::string& name) const
    {
        const auto thread = contract::identifier(owner.at("thread"));
        const auto storage = contract::identifier(owner.at("storage"));
        const auto record = contract::identifier(owner.at("record"));
        const auto& type = service::findType(program_, field(source, record).name);
        const auto& members = owner.at("members");
        tools::require(members.is_object() && !members.empty() && members.size() <= 128,
            "invalid snapshot publication members");
        std::set<std::string> targets{thread, storage};
        tools::require(targets.size() == 2, "snapshot publication storage overlaps");
        const auto local = name + "_record";
        out << "        if (" << name << "." << thread << " != std::this_thread::get_id())\n"
            << "            return Result::Failure(\"snapshot publication requires its owning thread\");\n"
            << "        auto " << local << " = " << name << "." << storage << ";\n"
            << "        static_assert(std::is_trivially_copyable_v<decltype(" << local << ")>);\n";
        budget += " + sizeof(" + local + ")";
        std::map<std::string, std::map<std::string, Scalar>> bindings;
        for (const auto& [path, mapping] : members.items()) {
            const auto member = tools::text(mapping, "publication member", 256);
            const auto dot = member.find('.');
            const auto target = contract::identifier(member.substr(0, dot));
            const auto part = dot == std::string::npos ? "" : member.substr(dot + 1);
            tools::require(bindings[target].emplace(part, scalar(type, path, "value.field_" + record)).second,
                "duplicate snapshot publication member");
        }
        for (const auto& [target, parts] : bindings) {
            const auto slot = local + "." + target;
            if (parts.size() == 1 && parts.contains("")) {
                const auto& value = parts.at("");
                if (value.type == "uint32") {
                    out << "        if (!std::in_range<decltype(" << slot << ")>(" << value.access << "))\n"
                        << "            return Result::Failure(\"snapshot member outside storage range\");\n"
                        << "        " << slot << " = static_cast<decltype(" << slot << ")>(" << value.access << ");\n";
                } else if (value.type == "int") {
                    out << "        static_assert(std::is_integral_v<decltype(" << slot << ")>);\n"
                        << "        " << slot << " = std::bit_cast<decltype(" << slot << ")>(" << value.access << ");\n";
                } else {
                    out << "        static_assert(std::is_same_v<decltype(" << slot << "), decltype("
                        << value.access << ")>);\n        " << slot << " = " << value.access << ";\n";
                }
            } else {
                tools::require(parts.size() == 2 && parts.contains("low") && parts.contains("high") &&
                    parts.at("low").type == "uint32" && parts.at("high").type == "uint32",
                    "packed snapshot storage requires two uint32 halves");
                out << "        static_assert(std::is_same_v<decltype(" << slot << "), std::uint64_t>);\n"
                    << "        " << slot << " = " << parts.at("low").access
                    << " | (std::uint64_t{" << parts.at("high").access << "} << 32);\n";
            }
        }
        commit << "        " << name << "." << storage << " = " << local << ";\n";
        const auto& arrays = owner.at("arrays");
        tools::require(arrays.is_array() && arrays.size() <= 16, "invalid publication array count");
        std::size_t index = 0;
        for (const auto& array : arrays) {
            tools::exactObject(array, {"rows", "index", "value", "storage"}, {}, "publication array");
            const auto member = contract::identifier(array.at("storage"));
            tools::require(targets.insert(member).second, "snapshot publication storage overlaps");
            const auto rows = contract::identifier(array.at("rows"));
            const auto& list = field(source, rows);
            tools::require(list.name == "List" && list.arguments.size() == 1, "publication array requires a list");
            const auto& row = service::findType(program_, list.arguments.front().name);
            const auto key = contract::identifier(array.at("index"));
            const auto value = contract::identifier(array.at("value"));
            tools::require(field(row, key).name == "int" && field(row, value).name == "int",
                "publication array requires integer indices and values");
            const auto items = name + "_items_" + std::to_string(index++);
            out << "        decltype(" << name << "." << member << ") " << items << "{};\n"
                << "        {\n            using Array = decltype(" << items << ");\n"
                << "            using Element = typename Array::value_type;\n"
                << "            static_assert(std::is_integral_v<Element> || std::is_enum_v<Element>);\n"
                << "            std::bitset<std::tuple_size_v<Array>> assigned;\n"
                << "            for (const auto& row : value.field_" << rows << ") {\n"
                << "                const auto key = row.field_" << key << ";\n"
                << "                const auto item = row.field_" << value << ";\n"
                << "                if (key < 0 || static_cast<std::size_t>(key) >= " << items << ".size())\n"
                << "                    return Result::Failure(\"snapshot index outside storage\");\n"
                << "                const auto fits = []<class T>(std::int64_t input) {\n"
                << "                    if constexpr (std::is_enum_v<T>)\n"
                << "                        return std::in_range<std::underlying_type_t<T>>(input);\n"
                << "                    else\n                        return std::in_range<T>(input);\n"
                << "                };\n"
                << "                if (!fits.template operator()<Element>(item))\n"
                << "                    return Result::Failure(\"snapshot element outside storage range\");\n"
                << "                const auto next = static_cast<Element>(item);\n"
                << "                if (assigned[key] && " << items << "[key] != next)\n"
                << "                    return Result::Failure(\"conflicting snapshot entries\");\n"
                << "                assigned.set(key);\n                " << items << "[key] = next;\n"
                << "            }\n        }\n";
            budget += " + sizeof(" + items + ") + sizeof(std::bitset<std::tuple_size_v<decltype(" + items + ")>>)";
            commit << "        " << name << "." << member << " = " << items << ";\n";
        }
    }

    const Program& program_;
    const Json& mapping_;
};
}
