// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ProjectDocumentation.hpp"
#include "DocumentationOutput.hpp"

#include <algorithm>
#include <set>

namespace pipelang::tools {
namespace {

constexpr std::size_t sdkArtifactByteLimit = 4U << 20;

bool within(const fs::path& path, const fs::path& directory)
{
    const auto relative = path.lexically_relative(directory);
    return path == directory ||
           (!relative.empty() && relative.begin()->generic_string() != "..");
}

std::string atSource(const std::string& path, std::size_t offset, const std::string& message)
{
    return path + ":" + std::to_string(offset) + ": " + message;
}

}

void publishProjectDocumentation(const SourceLibrarySdk& sdk, const fs::path& projectRoot,
                                 const fs::path& sourceRoot, const fs::path& entry,
                                 const fs::path& sourceLibraries, const fs::path& output,
                                 const std::vector<std::string>& selection)
{
    require(!selection.empty() && selection.size() <= models::resourceBudget().declarations,
            "project-docs requires bounded explicit --select qualified type names");
    for (const auto& type : selection)
        text(type, "documentation type selection", 1024);
    require(output.is_absolute() && output.extension() == ".json" && !symbolicPath(output),
            "project documentation output must be an absolute .json path");
    portablePath(output.filename().generic_string());
    const auto parent = fs::weakly_canonical(output.parent_path());
    const auto destination = parent / output.filename();
    require(!within(destination, fs::weakly_canonical(sdk.prefix)),
            "project documentation output must be outside the installed SDK");
    const auto manifest = verifyManifest(sdk.prefix, sdk.manifest, sdk.manifestHash);
    const auto executable = executablePath();
    const auto executableRelative = executable.lexically_relative(fs::canonical(sdk.prefix)).generic_string();
    const auto executableHash = fileHash(executable);
    const auto& files = manifest.at("files");
    require(std::any_of(files.begin(), files.end(), [&](const Json& row) {
        return row.at("path") == executableRelative && row.at("sha256") == executableHash;
    }), "project-docs must run from the pinned SDK");
    const auto project = SourceProject::load(projectRoot, sourceRoot, entry, sourceLibraries, sdk);
    for (const auto& directory : project.sourceDirectories())
        require(!within(destination, fs::weakly_canonical(directory)),
                "project documentation output must be outside source roots");
    for (const auto& dependency : project.dependencies())
        require(destination != fs::weakly_canonical(dependency),
                "project documentation output cannot replace a project input");

    const DocumentationOutput publication(destination);
    Json graph;
    try {
        graph = models::documentProjectModules(project.modules(), project.entryModule(), selection);
    } catch (const models::Diagnostic& diagnostic) {
        throw std::runtime_error(atSource(diagnostic.path, diagnostic.offset, diagnostic.what()));
    }
    if (!graph.at("complete").get<bool>()) {
        std::string messages;
        for (const auto& diagnostic : graph.at("diagnostics")) {
            if (!messages.empty())
                messages += '\n';
            messages += atSource(diagnostic.at("path").get<std::string>(),
                                 diagnostic.at("offset").get<std::size_t>(),
                                 diagnostic.at("code").get<std::string>() + " " +
                                 diagnostic.at("message").get<std::string>());
        }
        throw std::runtime_error(messages);
    }

    // Publish fingerprints only for the source surfaces exposed by this graph.
    std::set<std::string> publishedPaths;
    for (const auto& symbol : graph.at("symbols"))
        publishedPaths.insert(symbol.at("path").get<std::string>());
    const auto receipt = project.receipt();
    const auto closurePaths = receipt.at("closure_sources").get<std::set<std::string>>();
    Json sources = Json::array();
    Json closure = Json::array();
    for (const auto& row : receipt.at("index")) {
        const auto& path = row.at("path").get_ref<const std::string&>();
        if (closurePaths.contains(path))
            closure.push_back({{"path", path}, {"sha256", row.at("sha256")}});
        if (publishedPaths.contains(row.at("path").get<std::string>()))
            sources.push_back({{"path", row.at("path")}, {"sha256", row.at("sha256")}});
    }
    graph["provenance"] = {{"sdk_manifest_sha256", sdk.manifestHash},
        {"producer_sha256", executableHash}, {"closure_sha256", sha256(canonical(closure))},
        {"sources", std::move(sources)}};
    if (receipt.contains("source_libraries")) {
        auto pins = receipt.at("source_libraries");
        for (auto& pin : pins)
            pin.erase("root");
        graph["provenance"]["source_libraries_sha256"] = sha256(canonical(pins));
    }

    const auto bytes = canonical(graph);
    require(bytes.size() <= models::resourceBudget().outputBytes, "documentation output_bytes resource budget exceeded");
    project.verifyUnchanged();
    verifyManifest(sdk.prefix, sdk.manifest, sdk.manifestHash);
    require(bytes.size() <= sdkArtifactByteLimit, "documentation exceeds the 4 MiB SDK artifact input limit");
    publication.write(bytes);
}

}
