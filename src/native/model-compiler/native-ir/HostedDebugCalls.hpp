// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <map>
#include <ostream>
#include <string_view>

namespace pipelang::models::native_ir {

// A local tail jump needs one external relocation per runtime operation.
// Keep the original call sites, source locations and status checks. Emit
// only the targets referenced by this module.
class HostedDebugCalls final {
public:
    /// Enable shared local tail calls or write direct runtime references when disabled.
    explicit HostedDebugCalls(bool enabled)
        : enabled_(enabled)
    {
    }

    /// Write the target name. Enabled mode retains the first signature for each
    /// name. Keep name and arguments alive and unchanged through the last emit
    /// and any subsequent target lookups. Disabled mode retains neither view.
    void writeTarget(std::ostream& output, std::string_view name, std::string_view arguments,
                     bool returnsStatus = true)
    {
        if (!enabled_) {
            output << "pipelang_native_v19_" << name;
            return;
        }
        targets_.try_emplace(name, Signature{arguments, returnsStatus});
        output << ".pipe.runtime." << name;
    }

    /// Emit one forwarding definition per retained target, or nothing when disabled.
    void emit(std::ostream& output) const
    {
        for (const auto& [name, signature] : targets_) {
            const auto type = signature.returnsStatus ? "i32" : "void";
            output << "define private " << type << " @.pipe.runtime." << name
                   << '(' << signature.arguments << ") {\n  ";
            if (signature.returnsStatus)
                output << "%status = ";
            output << "musttail call " << type << " @pipelang_native_v19_" << name
                   << '(' << signature.arguments << ")\n";
            if (signature.returnsStatus)
                output << "  ret i32 %status\n";
            else
                output << "  ret void\n";
            output << "}\n";
        }
    }

private:
    struct Signature {
        std::string_view arguments;
        bool returnsStatus;
    };

    bool enabled_;
    std::map<std::string_view, Signature> targets_;
};

}
