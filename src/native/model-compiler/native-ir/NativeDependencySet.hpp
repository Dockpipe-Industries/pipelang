// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Target.hpp"
#include "../../support/support.hpp"

namespace pipelang::models::native_ir {

class NativeDependencySet {
public:
    NativeDependencySet(const Target& target, const tools::fs::path& manifest, std::string digest);

    void requireOperations(const std::set<std::string>& operations) const;
    void requireCleanup(const std::set<std::string>& operations) const;
    void requireNonblocking(const std::set<std::string>& operations) const;
    using Services = std::set<std::string, std::less<>>;
    const Services* servicesFor(const std::string& operation) const;
    void verifySources(const tools::fs::path& output) const;
    std::vector<tools::fs::path> stage(const tools::fs::path& directory) const;

private:
    struct Archive {
        std::string name;
        std::string digest;
        std::vector<std::string> operations;
    };

    const Target& target_;
    tools::fs::path manifest_;
    std::string digest_;
    std::vector<Archive> archives_;
    std::set<std::string> operations_;
    std::set<std::string> nonblocking_;
    std::set<std::string> cleanup_;
    std::map<std::string, Services> services_;
};

}
