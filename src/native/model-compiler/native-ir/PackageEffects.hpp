// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../sdk-tools/SourceProject.hpp"

#include <optional>

namespace pipelang::models::native_ir {

struct ScalarFunction;
struct ScalarProgram;

// One build can witness only the concrete package operations it reaches.
// Keep the full reverse graph, including edges to an already visited callee.
class PackageEffects {
public:
    PackageEffects(tools::Arguments& arguments, bool projectBuild, bool printingLock);

    bool active() const { return print_ || !path_.empty() || publisherBound_; }
    bool printing() const { return print_; }
    bool requiresCoverage() const { return requireCoverage_; }
    const std::string& digest() const { return digest_; }
    const std::string& output() const { return output_; }

    void checkOutput(const tools::fs::path& destination) const;
    void admit(const tools::SourceProject& project, const tools::Json& publisherOperations,
               std::string_view target);
    void entry(const ScalarFunction& function);
    void call(const ScalarFunction& caller, const ScalarFunction& callee);
    void demand(const ScalarFunction& function, std::string_view capability, std::size_t offset,
                std::string_view nativeOperation = {});
    using Parents = std::map<const ScalarFunction*, const ScalarFunction*>;
    void finish(const ScalarProgram& program, std::string_view target, const Parents& parents);
    void verifyUnchanged() const;

private:
    struct Operation {
        std::string source;
        std::size_t offset;
        std::string method;
        auto operator<=>(const Operation&) const = default;
    };

    using Services = std::set<std::string, std::less<>>;
    using Declarations = std::map<Operation, Services>;
    Declarations readOperations(const tools::Json& operations, const tools::SourceProject& project,
                                std::string_view target) const;
    struct Requirement {
        const ScalarFunction* function;
        // References a stable node in services_, never a temporary CLI value.
        std::string_view service;
        std::size_t useOffset;
        std::optional<std::size_t> next;
        std::string_view nativeOperation;
    };

    void propagate();
    [[noreturn]] void rejectOmission(const ScalarFunction& boundary, std::string_view service,
                                     std::string_view target, const Parents& parents,
                                     bool missingDeclaration) const;

    bool print_;
    bool requireCoverage_;
    bool publisherBound_ = false;
    tools::fs::path path_;
    std::string digest_;
    std::string output_;
    tools::Json sdkImports_ = tools::Json::array();
    std::map<std::string, std::string, std::less<>> descriptors_;
    Declarations declarations_;
    std::map<const ScalarFunction*, std::vector<const ScalarFunction*>> callers_;
    std::map<const ScalarFunction*, Services> services_;
    std::vector<Requirement> requirements_;
    std::set<const ScalarFunction*> boundaries_;
    std::set<std::string, std::less<>> installedLibraries_;
};

}
