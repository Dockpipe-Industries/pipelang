// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../support/support.hpp"
#ifdef _WIN32
#include "../support/WindowsProcessPlatform.hpp"
#endif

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
    int restore(tools::Arguments& arguments, std::vector<std::string>& invocation, bool checkedScalar);

    /// Stage the private link output after a successful build while both leases are held.
    int publishApplication() const;

private:
#ifdef _WIN32
    windows_process::Handle projectLease;
    windows_process::Handle cacheLease;
    windows_process::Handle cacheDirectory;
#else
    int projectLease = -1;
    int cacheLease = -1;
#endif
    bool local = false;
    tools::fs::path pendingRestore;
    tools::fs::path linkDirectory;
    tools::fs::path applicationOutput;
    tools::fs::path applicationProject;
    std::string applicationManifest;

    int run(const std::string& operation,
        const tools::fs::path& project,
        tools::Arguments& arguments,
        bool building);
};

}
