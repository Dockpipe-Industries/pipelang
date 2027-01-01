// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ScalarFunction.hpp"
#include <map>

namespace pipelang::models::native_ir {

// This checks a scalar callee of a platform interrupt wrapper. It does not
// select an interrupt calling convention or certify a stack size in bytes.
inline void checkInterruptContract(const ScalarProgram& program, std::string_view target,
                                   std::size_t maximumDepth)
{
    using Path = std::vector<const ScalarFunction*>;
    std::map<std::string_view, const ScalarFunction*> symbols;
    std::map<const ScalarFunction*, std::size_t> deepest;
    std::vector<Path> pending;
    for (const auto& function : program.functions) {
        symbols.emplace(function.symbol, &function);
        if (function.exported)
            pending.push_back({&function});
    }
    if (pending.empty())
        throw Diagnostic("interrupt contract requires an exported scalar entry", 0);

    while (!pending.empty()) {
        auto path = std::move(pending.back());
        pending.pop_back();
        const auto& function = *path.back();
        // Revisit shared helpers reached through a deeper route. A shortest
        // witness traversal would miss a limit violation through a diamond.
        auto& depth = deepest[&function];
        if (depth >= path.size())
            continue;
        depth = path.size();

        const auto reject = [&](std::size_t offset, std::string reason) {
            std::string message = "target " + std::string(target) + " interrupt " + reason + " on path ";
            for (const auto* step : path) {
                message += step->name;
                if (step != path.back())
                    message += " -> ";
            }
            Diagnostic error(message, offset);
            error.path = function.sourceFile;
            throw error;
        };

        if (function.mode != FunctionMode::Scalar)
            reject(function.offset, "requires scalar code");
        // Scalar lowering admits no loops or recursion. Explicitly reject
        // new effectful operations even if scalar lowering expands later.
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                const auto& operation = instruction.operation;
                if (std::holds_alternative<Load>(operation) ||
                    std::holds_alternative<Store>(operation) ||
                    std::holds_alternative<Compare>(operation))
                    continue;

                const auto* call = std::get_if<DirectCall>(&operation);
                if (!call || call->abi != CallAbi::Scalar)
                    reject(instruction.offset, "permits only local loads, stores, comparisons and scalar calls");

                const auto found = symbols.find(call->destination);
                if (found == symbols.end())
                    reject(instruction.offset, "cannot call an external symbol");
                const auto* callee = found->second;
                if (std::ranges::find(path, callee) != path.end())
                    reject(instruction.offset, "cannot recurse into " + callee->name);
                if (depth >= maximumDepth)
                    reject(instruction.offset, "exceeds call depth " + std::to_string(maximumDepth) +
                        " calling " + callee->name);
                auto next = path;
                next.push_back(callee);
                pending.push_back(std::move(next));
            }
            if (!block.exit || !(std::holds_alternative<Jump>(*block.exit) ||
                std::holds_alternative<Branch>(*block.exit) || std::holds_alternative<Return>(*block.exit) ||
                std::holds_alternative<Unreachable>(*block.exit)))
                reject(block.exitOffset, "requires synchronous control flow");
        }
    }
}

}
