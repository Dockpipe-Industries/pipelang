// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SourceProject.hpp"

#include <map>
#include <vector>

namespace pipelang::tools {

struct PackageEntryContract {
    std::string entry;
    std::string mode;
    std::string symbol;
    std::vector<std::string> methods;
    std::vector<std::string> modelExports;
    std::string constructor;
    std::string composition;
    bool snapshot;
    bool multipleTasks;
    bool objectReferences;
    bool activeHostFloating;
    bool processEntry;
};


// The package client owns resolution. This companion lock binds its v1
// graph to the target and the descriptors actually admitted by SourceProject.
// Leave paths and the machine-local restore directory out of the identity.
class PackageTargetLock {
public:
    PackageTargetLock(Arguments& arguments, const fs::path& root, const std::string& targetDigest,
                      const std::string& providerDigest = {});
    bool printing() const { return print_; }
    const Json& publisherOperations() const { return publisherOperations_; }
    void admit(const SourceProject& project, const fs::path& references,
               const std::string& effectsDigest, bool printingEffects,
               bool fullCoverage, const PackageEntryContract& contract,
               const SourceLibrarySdk& sdk, const fs::path& linker);
    void checkOutput(const fs::path& output, const fs::path& description) const;
    void verifyLinker() const;
    void verifyUnchanged() const;
    std::string_view output() const;

private:
    fs::path root_;
    std::string targetDigest_;
    std::string providerDigest_;
    fs::path linker_;
    std::string linkerDigest_;
    bool print_;
    bool standaloneLibraries_ = false;
    std::map<fs::path, std::string> localInputs_;
    std::map<fs::path, std::string> hostInputs_;
    std::map<fs::path, std::string> publisherInputs_;
    Json publisherOperations_;
    fs::path path_;
    std::string pin_;
    std::string projectHash_;
    fs::path releasePath_;
    std::string releasePin_;
    std::string lockHash_;
    std::string document_;
};

}
