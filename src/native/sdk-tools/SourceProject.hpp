// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "manifest.hpp"
#include "../model-compiler/compiler.hpp"

#include <map>

namespace pipelang::tools {

// Filesystem admission owns bytes and drift checks. Module/import syntax and
// source identities remain owned by the model compiler's parser.
struct SourceLibrarySdk {
    fs::path prefix;
    fs::path manifest;
    std::string manifestHash;
};

struct AuthoredProjectSource {
    fs::path path;
    bool library = false;
};

class SourceProject {
public:
    static SourceProject load(const fs::path& projectRoot, const fs::path& sourceRoot,
                              const fs::path& entry, const fs::path& sourceLibraries = {},
                              const SourceLibrarySdk& sdk = {});
    const std::vector<fs::path>& dependencies() const;
    const std::vector<fs::path>& sourceDirectories() const;
    const std::string& entryModule() const;
    const std::vector<models::ModuleSource>& modules() const;
    const std::map<std::string, AuthoredProjectSource>& authoredSources() const;
    Json request(const std::string& nameSpace) const;
    /// Verified view sources keyed by library name and portable path.
    const Json& packagedViews() const { return packagedViews_; }
    Json receipt() const;
    Json information() const;
    void verifyUnchanged() const;

private:
    fs::path projectRoot_;
    fs::path sourceRoot_;
    fs::path entryPath_;
    fs::path sourceLibraries_;
    std::string sourceLibrariesHash_;
    SourceLibrarySdk sdk_;
    Json libraries_;
    Json packagedViews_ = Json::object();
    std::vector<fs::path> sourceDirectories_;
    std::string entryModule_;
    std::vector<models::ModuleSource> modules_;
    std::map<std::string, AuthoredProjectSource> authoredSources_;
    Json index_;
    std::vector<fs::path> dependencies_;
    models::ResourceBudget budget_;
};

Json projectInformation(const fs::path& prefix, const fs::path& manifest,
                        const std::string& manifestHash, const fs::path& projectRoot,
                        const fs::path& sourceRoot, const fs::path& entry,
                        const fs::path& sourceLibraries = {});

}
