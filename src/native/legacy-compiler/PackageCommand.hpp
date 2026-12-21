// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../support/support.hpp"

namespace pipelang::cli {

/// Retain the project and cache leases until the compiler has consumed the sources.
class PackageSession {
public:
    PackageSession() = default;
    PackageSession(const PackageSession&) = delete;
    PackageSession& operator=(const PackageSession&) = delete;
    ~PackageSession();

    /// Parse a package subcommand and return the installed engine's status.
    int command(int argc, char** argv);

    /// Add resolved references to a project build without changing the lock.
    int restore(tools::Arguments& arguments, std::vector<std::string>& invocation);

private:
    int projectLease = -1;
    int cacheLease = -1;

    int run(const std::string& operation,
        const tools::fs::path& project,
        tools::Arguments& arguments,
        bool building);
};

}
