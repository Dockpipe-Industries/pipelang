// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "syntax.hpp"

#include <charconv>

namespace pipelang::models {

// Specialize only private model storage. A value passed to another operation,
// rebound, iterated or returned must retain the ordinary Array representation.
class InlineArrayFields {
public:
    explicit InlineArrayFields(const Declaration& model) {
        for (std::size_t index = 0; index < model.fields.size(); ++index) {
            const auto& field = model.fields[index];
            if (field.visible || field.protectedMember || field.type.name != "Array")
                continue;
            const auto& element = field.type.arguments.front().name;
            if (element != "int" && element != "uint32" && element != "bool")
                continue;
            const auto extent = initialExtent(model, index);
            if (extent > 0)
                candidates_.emplace(field.name, extent);
        }
        if (candidates_.empty())
            return;

        for (const auto& method : model.methods) {
            for (const auto& initializer : method.fieldInitializers)
                inspect(initializer);
            inspect(method.body);
        }
    }

    std::size_t select(const Field& field) {
        const auto found = candidates_.find(field.name);
        if (found == candidates_.end() || found->second > remaining_)
            return 0;
        remaining_ -= found->second;
        return found->second;
    }

private:
    static std::size_t initialExtent(const Declaration& model, std::size_t index) {
        std::size_t extent = 0;
        for (const auto& method : model.methods) {
            if (!method.constructor)
                continue;
            if (index >= method.fieldInitializers.size())
                return 0;
            const auto& expression = method.fieldInitializers[index];
            if (!expression || expression->resolution != "collection_construct" ||
                expression->children.size() != 3 || expression->children[1]->kind != "integer")
                return 0;

            const auto& text = expression->children[1]->text;
            std::size_t size = 0;
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), size);
            if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
                size == 0 || (extent && extent != size))
                return 0;
            extent = size;
        }
        return extent;
    }

    void inspect(const Expr& node) {
        if (!node || candidates_.empty())
            return;
        if (node->resolution == "field") {
            candidates_.erase(node->text);
            return;
        }
        if (node->kind == "member" && node->resolution == "list" &&
            node->children.front()->resolution == "field")
            return;
        if ((node->resolution == "collection_read_at" || node->resolution == "collection_mutate_set") &&
            node->children.front()->children.front()->resolution == "field") {
            for (std::size_t i = 1; i < node->children.size(); ++i)
                inspect(node->children[i]);
            return;
        }
        for (const auto& child : node->children)
            inspect(child);
    }

    void inspect(const std::vector<Statement>& statements) {
        for (const auto& statement : statements) {
            inspect(statement.expression);
            inspect(statement.target);
            inspect(statement.initialization);
            inspect(statement.body);
            inspect(statement.iteration);
            inspect(statement.alternative);
            inspect(statement.cleanup);
        }
    }

    std::map<std::string, std::size_t> candidates_;
    // Bound the additional elements across a single model transaction to 4 KiB.
    std::size_t remaining_ = 4096 / sizeof(std::int64_t);
};

}
