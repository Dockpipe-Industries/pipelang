// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "CppContract.hpp"
#include "CppServiceModel.hpp"

#include <sstream>

namespace pipelang::models::native_ir {

/// Map a session's typed outcome to a native Success/Cancelled/Failure
/// contract while keeping the original delivery API available to inspectors.
class SnapshotOutcome {
    using Json = tools::Json;

public:
    SnapshotOutcome(const Program& program, const Json& mapping)
        : program_(program), mapping_(mapping) {}

    void headers(std::ostream& output) const
    {
        for (const auto& binding : mapping_.at("delivery")) {
            if (!binding.contains("result"))
                continue;
            const auto& result = binding.at("result");
            tools::exactObject(result, {"header", "type", "error", "code", "message",
                "thread", "invalid", "wrongThread"}, {}, "snapshot delivery result");
            output << "#include <" << contract::headerPath(result.at("header")) << ">\n";
        }
    }

    template<class FieldLookup>
    void emit(std::ostream& body, const std::string& method, const Declaration& error,
        bool statusOnly, FieldLookup field) const
    {
        const auto& result = mapping_.at("delivery").at(method).at("result");
        const auto message = contract::identifier(result.at("message"));
        const auto code = contract::identifier(result.at("code"));
        const auto& optional = field(error, code);
        tools::require(field(error, message).name == "string" && optional.name == "Optional" &&
            optional.arguments.size() == 1, "delivery result requires a message and optional error code");
        const auto& codes = service::findType(program_, optional.arguments.front().name);
        const auto thread = contract::identifier(result.at("thread"));
        const auto invalid = contract::identifier(result.at("invalid"));
        tools::require(codes.kind == "Enum" &&
            std::ranges::find(codes.values, thread) != codes.values.end() &&
            std::ranges::find(codes.values, invalid) != codes.values.end(),
            "delivery result requires declared admission and conversion error codes");

        body << "    static ::" << contract::qualified(result.at("type")) << " invoke_" << method
             << "(Session& session";
        std::string arguments;
        std::size_t index = 0;
        for (const auto& owner : mapping_.at("owners")) {
            const auto name = "owner_" + std::to_string(index++);
            body << ", ::" << contract::qualified(owner.at("class")) << "& " << name;
            arguments += ", " + name;
        }
        body << ", std::stop_token cancellation)\n    {\n"
             << "        using Return = ::" << contract::qualified(result.at("type")) << ";\n"
             << "        using Code = ::" << contract::qualified(result.at("error")) << ";\n"
             << "        pipelang::native_app_v19::HostedStopToken token(cancellation);\n"
             << "        const auto delivery = call_" << method << "(session" << arguments << ", token.token());\n"
             << "        if (!delivery.response)\n"
             << "            return Return::Failure(Code::" << thread << ", "
             << contract::quotedMessage(result.at("wrongThread")) << ");\n"
             << "        const auto& response = *delivery.response;\n"
             << "        if (response.outcome != Outcome::Success) {\n"
             << "            const auto& fault = std::get<1>(response.payload);\n"
             << "            const auto& message = fault.field_" << message << ";\n"
             << "            if (response.outcome == Outcome::Cancelled)\n"
             << "                return Return::Cancelled(message);\n"
             << "            const auto& code = fault.field_" << code << ";\n"
             << "            if (!code)\n"
             << "                return Return::Failure(Code::" << invalid << ", message);\n"
             << "            switch (*code) {\n";
        for (const auto& item : codes.values) {
            const auto name = contract::identifier(item);
            body << "            case std::remove_cvref_t<decltype(*code)>::member_" << name << ":\n"
                 << "                return Return::Failure(Code::" << name << ", message);\n";
        }
        body << "            default:\n"
             << "                return Return::Failure(Code::" << invalid << ", message);\n"
             << "            }\n"
             << "        }\n"
             << "        if (delivery.publication.is_failure())\n"
             << "            return Return::Failure(Code::" << invalid << ", delivery.publication.error());\n";
        if (statusOnly) {
            body << "        return Return::Success({});\n    }\n\n";
            return;
        }

        tools::require(mapping_.contains("collections") && mapping_.at("collections").contains(method),
            "delivery result requires a collection for the same method");
        const auto& collection = mapping_.at("collections").at(method);
        body << "        std::vector<::" << contract::qualified(collection.at("type")) << "> rows;\n"
             << "        const auto projected = collect_" << method << "(std::get<0>(response.payload), rows);\n"
             << "        if (projected.is_failure())\n"
             << "            return Return::Failure(Code::" << invalid << ", projected.error());\n"
             << "        return Return::Success(std::move(rows));\n    }\n\n";
    }

private:
    const Program& program_;
    const Json& mapping_;
};

}
