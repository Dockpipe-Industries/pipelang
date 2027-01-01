// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "LinuxDeployment.hpp"
#include "ScalarFunction.hpp"
#include "Target.hpp"
#include "../ServiceCapability.hpp"

#include <map>
#include <set>

namespace pipelang::models::native_ir {

class PackageEffects;
class NativeDependencySet;

class TargetCapabilities {
public:
    TargetCapabilities(const Target& target, const std::vector<std::string>& selections,
                       std::string_view deployment = {})
        : targetName_(deployment.empty() ? target.name : deployment)
    {
        if (selections.empty()) {
            unrestricted_ = deployment.empty() && !target.runtimeTriple.empty() && !target.restrictedLinuxServices;
            return;
        }
        if (selections.size() != 1)
            throw std::invalid_argument("select --target-capabilities at most once");
        std::string_view remaining = selections.front();
        if (remaining == "none")
            return;
        for (;;) {
            const auto comma = remaining.find(',');
            const auto name = remaining.substr(0, comma);
            if (!known(name))
                throw std::invalid_argument("unknown target capability '" + std::string(name) + "'");
            if (target.runtimeTriple.empty())
                throw std::invalid_argument(targetName_ + " has no runtime for " + std::string(name));
            if (!deployment.empty()) {
                const auto* board = linuxDeployment(deployment);
                if (!board || board->backend != target.name || !board->supports(name))
                    throw std::invalid_argument(targetName_ + " has no qualified provider for " + std::string(name));
            }
            if (target.restrictedLinuxServices && !hasLinuxProvider(target, name))
                throw std::invalid_argument(targetName_ + " has no qualified provider for " + std::string(name));
            if (!allowed_.emplace(name).second)
                throw std::invalid_argument("duplicate target capability " + std::string(name));
            if (comma == std::string_view::npos)
                break;
            remaining.remove_prefix(comma + 1);
        }
    }

    static bool known(std::string_view name)
    {
        return serviceIndex(name) != serviceNames.size();
    }

    const auto& allowed() const
    {
        return allowed_;
    }

    void check(const ScalarProgram& program, PackageEffects& effects, const NativeDependencySet* dependencies) const;

private:
    static bool hasLinuxProvider(const Target& target, std::string_view name)
    {
        if (target.name != "linux-i686-sse2-hosted" && target.name != "linux-rv64gc-hosted")
            return false;
        // Explicit opt-in only. New service names need independent provider evidence.
        return name == "filesystem" || name == "synchronization" || name == "process" ||
               name == "network" || name == "host" || name == "native";
    }

    std::string targetName_;
    bool unrestricted_ = false;
    std::set<std::string, std::less<>> allowed_;
};

}
