// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ProjectAnalysis.hpp"

#include "../model-compiler/analysis/ManagedChildCleanup.hpp"
#include "../model-compiler/ResourceBudget.hpp"

#include <algorithm>
#include <optional>
#include <set>
#include <tuple>

namespace pipelang::tools {
namespace {

constexpr auto ruleId = "PL1001";

std::optional<std::string> sourceUri(const fs::path& path, const fs::path& repository)
{
    const auto relative = path.lexically_relative(repository);
    if (relative.empty() || *relative.begin() == "..")
        return std::nullopt;

    std::string uri;
    constexpr std::string_view digits = "0123456789ABCDEF";
    for (const unsigned char byte : relative.generic_u8string()) {
        if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
            (byte >= '0' && byte <= '9') || byte == '/' || byte == '-' || byte == '.' || byte == '_' || byte == '~') {
            uri += static_cast<char>(byte);
        } else {
            uri += '%';
            uri += digits[byte >> 4];
            uri += digits[byte & 15];
        }
    }
    return uri;
}

class SourceCoordinates {
public:
    explicit SourceCoordinates(std::string_view source) : size_(source.size())
    {
        for (std::size_t index = 0; index < source.size(); ++index) {
            const auto byte = static_cast<unsigned char>(source[index]);
            if (byte == '\n')
                lineStarts_.push_back(index + 1);
            else if ((byte & 0xc0) == 0x80)
                continuationBytes_.push_back(index);
        }
    }

    Json location(const std::string& uri, std::size_t offset) const
    {
        require(offset <= size_, "invalid authored analysis location");
        const auto nextLine = std::upper_bound(lineStarts_.begin(), lineStarts_.end(), offset);
        const auto line = static_cast<std::size_t>(nextLine - lineStarts_.begin());
        const auto start = *(nextLine - 1);
        const auto first = std::lower_bound(continuationBytes_.begin(), continuationBytes_.end(), start);
        const auto last = std::lower_bound(first, continuationBytes_.end(), offset);
        const auto column = offset - start - static_cast<std::size_t>(last - first) + 1;
        return {{"physicalLocation", {{"artifactLocation", {{"uri", uri}}},
                                      {"region", {{"startLine", line}, {"startColumn", column}}}}}};
    }

private:
    std::size_t size_;
    std::vector<std::size_t> lineStarts_{0};
    std::vector<std::size_t> continuationBytes_;
};

}

std::string analyzeProject(const SourceProject& project, const fs::path& repositoryRoot)
{
    std::map<std::string, std::string_view> sources;
    for (const auto& module : project.modules())
        sources.emplace(module.path, module.source);

    std::map<std::string, SourceCoordinates> coordinates;
    Json results = Json::array();
    std::set<std::tuple<std::string, std::size_t, models::ManagedChildProblem>> reported;
    std::size_t outputBytes = 0;
    const auto checked = models::CheckedProgram::project(project.modules(), project.entryModule());
    models::CheckedMethods methods;
    for (const auto& declaration : checked.definition().declarations) {
        for (const auto& method : declaration.methods)
            methods.try_emplace(method.identity, &method);
    }
    for (const auto& declaration : checked.definition().declarations) {
        if (!sources.contains(declaration.originPath))
            continue;
        const auto& authored = project.authoredSources().at(declaration.originPath);
        const auto uri = sourceUri(authored.path, repositoryRoot);
        require(uri.has_value() || authored.library, "project source is outside --repository-root");
        for (const auto& method : declaration.methods) {
            for (const auto& finding : models::checkManagedChildCleanup(method, methods)) {
                require(uri.has_value(), "PL1001 finding in source library outside --repository-root: " +
                    declaration.originPath);
                if (!reported.emplace(*uri, finding.offset, finding.problem).second)
                    continue;

                const auto& source = coordinates.try_emplace(declaration.originPath, sources.at(declaration.originPath)).first->second;
                const auto missing = finding.problem == models::ManagedChildProblem::MissingStop;
                const auto* message = missing ? "A managed child can leave this invocation without an attempt to stop it." :
                    "A Process.Stop outcome can be ignored before leaving this invocation.";
                Json result{{"ruleId", ruleId}, {"level", "warning"}, {"message", {{"text", message}}},
                    {"locations", Json::array({source.location(*uri, finding.offset)})}};
                if (finding.relatedOffset) {
                    auto related = source.location(*uri, *finding.relatedOffset);
                    related["id"] = 1;
                    related["message"] = {{"text", missing ? "Path leaves the invocation here." : "Managed child starts here."}};
                    result["relatedLocations"] = Json::array({std::move(related)});
                }
                outputBytes += result.dump().size() + 2;
                require(outputBytes <= models::resourceBudget().outputBytes, "SARIF output_bytes resource budget exceeded");
                results.push_back(std::move(result));
            }
        }
    }

    Json driver{{"name", "PipeLang"}, {"rules", Json::array({
        {{"id", ruleId}, {"name", "ManagedChildCleanup"},
         {"shortDescription", {{"text", "Stop managed children and check their cleanup outcome."}}}}
    })}};
    Json run{{"tool", {{"driver", std::move(driver)}}},
             {"automationDetails", {{"id", "pipelang/native-analysis"}}},
             {"columnKind", "unicodeCodePoints"}, {"results", std::move(results)}};
    auto output = Json{{"version", "2.1.0"}, {"$schema", "https://json.schemastore.org/sarif-2.1.0.json"},
                       {"runs", Json::array({std::move(run)})}}.dump() + '\n';
    require(output.size() <= models::resourceBudget().outputBytes, "SARIF output_bytes resource budget exceeded");
    return output;
}

}
