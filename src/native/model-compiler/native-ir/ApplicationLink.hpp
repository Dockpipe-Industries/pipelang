// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Target.hpp"
#include "../../support/support.hpp"

namespace pipelang::models::native_ir {

class NativeDependencySet;
struct LinuxDeployment;

void publishHostedDependencies(const Target& target, const tools::fs::path& linker,
                               const tools::fs::path& output, std::string_view object,
                               std::string_view hostSymbol,
                               const std::function<void()>& verifySources,
                               const NativeDependencySet& dependencies,
                               const std::set<std::string>& operations);

struct MacApplicationTools {
    tools::fs::path sysroot;
    std::string sdkVersion;
    tools::fs::path dsymutil;
    std::string deploymentTarget;
};

class ApplicationLink {
public:
    ApplicationLink(const Target& target, const tools::fs::path& sdk, std::string digest,
                    const tools::fs::path& linker, const tools::fs::path& output, const tools::fs::path& symbols,
                    MacApplicationTools mac, const tools::fs::path& resourceBudget, bool linuxSharedRuntime,
                    const LinuxDeployment* deployment);
    void publish(std::string_view object, const std::function<void()>& verifySources,
                 const NativeDependencySet* dependencies,
                 const std::set<std::string>& operations,
                 const std::set<std::string>& runtimeImports) const;

private:
    struct SdkDetails {
        bool hasLinuxMath = false;
        bool hasSharedProviderLibraries = false;
        std::vector<std::string> windowsSystemLibraries;
        std::string sharedRuntimeDigest;
    };

    SdkDetails verifySdk() const;

    Target target_;
    tools::fs::path sdk_;
    std::string digest_;
    tools::fs::path linker_;
    tools::fs::path output_;
    tools::fs::path symbols_;
    MacApplicationTools mac_;
    bool linuxSharedRuntime_;
    const LinuxDeployment* deployment_;
    SdkDetails sdkDetails_;
};

}
