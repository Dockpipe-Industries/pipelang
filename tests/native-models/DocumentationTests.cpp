// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "DocumentationTests.hpp"
#include "../../src/native/support/support.hpp"
#include "../../src/native/sdk-tools/DocumentationOutput.hpp"

#include <algorithm>
#include <map>

#ifdef __linux__
#include <cstdlib>
#endif

namespace {
using namespace pipelang::tools;
using namespace std::chrono_literals;

constexpr auto entrySource = R"pipe(module Fixture;
import Contract;
import External;

/// <summary>Calls <see cref="Tools.Choose(int)"/> and <see cref="Tools.Echo&lt;T&gt;(T)"/>.</summary>
/// <remarks>Pinned type <see cref="External.Box&lt;T&gt;"/>.</remarks>
public Class Api {
    /// <summary>Returns the number &amp; keeps its type.</summary>
    /// <param name="value">Input number.</param>
    /// <returns>The unchanged number.</returns>
    public pure int Use(int value) => Tools.Echo<int>(Tools.Choose(value));

    public pure int Undocumented() => 1;

    /// <summary>Private text must stay private.</summary>
    private pure int Secret() => 2;
}
/// <summary>Unselected public text must stay private to this build.</summary>
public Record Ignored {}
)pipe";

constexpr auto contract = R"pipe(module Contract;
public Class Tools {
    /// <summary>Chooses the number.</summary>
    public static pure int Choose(int value) => value;

    /// <summary>Chooses the string.</summary>
    public static pure string Choose(string value) => value;

    /// <typeparam name="T">Value type.</typeparam>
    public static pure T Echo<T>(T value) => value;
}
)pipe";

constexpr auto dependencyV1 = R"pipe(module External;
/// <summary>Original pinned box.</summary>
public Record Box<T> {
    public T Value;
}
)pipe";

constexpr auto dependencyV2 = R"pipe(module External;
/// <summary>Updated pinned box.</summary>
public Record Box<T> {
    /// <summary>Stored item.</summary>
    public T Value;
}
)pipe";

void writeProject(const fs::path& root, const std::string& entry)
{
    atomicWrite(root / "src/Entry.pipe", entry);
    atomicWrite(root / "src/Contract.pipe", contract);
    atomicWrite(root / "src/Unreachable.pipe",
                "/// <summary>Unreachable text.</summary>\npublic Record Unreachable {}\n");
}

void pinDependency(const fs::path& root, const fs::path& reference, const std::string& source)
{
    atomicWrite(root / "src/External.pipe", source);
    const auto descriptor = root / "library.json";
    atomicWrite(descriptor, canonical({{"protocol", "pipelang.source-library.v1"}, {"name", "Fixture.Dependency"},
        {"version", "0.1.0"}, {"source_root", "src"}, {"sources", Json::array({
            {{"path", "External.pipe"}, {"sha256", sha256(source)}}})}}));
    atomicWrite(reference, canonical({{"protocol", "pipelang.source-library-references.v1"},
        {"libraries", Json::array({{{"root", root.generic_string()}, {"descriptor", "library.json"},
            {"sha256", fileHash(descriptor)}}})}}));
}

ProcessResult emit(const fs::path& sdk, const fs::path& root, const fs::path& reference,
                   const fs::path& output, const std::vector<std::string>& selection =
                       {"Fixture.Api", "Contract.Tools", "External.Box"})
{
    const auto manifest = sdk / "share/pipelang-model/sdk-manifest.json";
    std::vector<std::string> command{nativeExecutable(sdk / "bin/pipelang-sdk-tool").string(), "project-docs",
        "--sdk-prefix", sdk.string(), "--sdk-manifest", manifest.string(),
        "--sdk-manifest-sha256", fileHash(manifest), "--project-root", root.string(), "--entry", "Entry.pipe",
        "--output", output.string()};
    if (!reference.empty())
        command.insert(command.end(), {"--source-libraries", reference.string()});
    for (const auto& type : selection)
        command.insert(command.end(), {"--select", type});
    return process(command, {}, 45s, 1U << 20);
}

std::string emitted(const fs::path& sdk, const fs::path& root, const fs::path& reference, const fs::path& output)
{
    const auto result = emit(sdk, root, reference, output);
    require(result.exit == 0, "installed documentation emission failed: " + result.output + result.diagnostic);
    return readFile(output, 4U << 20);
}

Json symbol(const Json& graph, const std::string& identity)
{
    const auto& symbols = graph.at("symbols");
    const auto found = std::find_if(symbols.begin(), symbols.end(),
        [&](const Json& row) { return row.at("id") == identity; });
    require(found != symbols.end(), "missing documentation symbol " + identity);
    return *found;
}

void diagnosticContracts(const fs::path& sdk, const fs::path& proof)
{
    const auto compiler = nativeExecutable(sdk / "bin/pipelang-modelc");
    const std::string source = R"pipe(module Diagnostic;
/// <summary>Wrong XML.</remarks>
public Record Markup {}

/// <summary>&remote;</summary>
public Record Entity {}

public Class Links {
    /// <param name="unknown">bad</param>
    /// <summary><see cref="Missing"/> <see cref="Pick"/></summary>
    public pure int Read() => 1;
    public pure int Pick(int value) => value;
    public pure string Pick(string value) => value;
}
// ordinary <summary> comments remain inert
/// <summary>Detached markup remains inert.

public Record Detached {}

/// <summary>Read <see cref="Open"/> or <see cref="Links"/>. &#x1f680;</summary>
public Class Derived : Base {}
public Class Base {
    public pure int Open() => 42;
}
)pipe";
    auto request = Json{{"protocol", "pipelang.documentation-project.v1"},
        {"entry", "Diagnostic"}, {"modules", Json::array({
            {{"name", "Diagnostic"}, {"path", "Diagnostic.pipe"}, {"source", source}}})}};
    const auto result = process({compiler.string()}, request.dump(), 45s, 4U << 20);
    require(result.exit == 0, "documentation protocol failed: " + result.output + result.diagnostic);
    const auto graph = parseJson(result.output);
    require(graph.at("complete") == false, "broken markup and references produced a complete graph");
    std::map<std::string, std::size_t> counts;
    for (const auto& diagnostic : graph.at("diagnostics")) {
        ++counts[diagnostic.at("code").get<std::string>()];
        require(diagnostic.at("path") == "Diagnostic.pipe" &&
                diagnostic.at("offset").get<std::size_t>() < source.size(), "unlocated documentation diagnostic");
    }
    require(counts == std::map<std::string, std::size_t>{
        {"PLDOC001", 2}, {"PLDOC002", 1}, {"PLDOC003", 1}, {"PLDOC004", 1}},
        "documentation diagnostics changed: " + graph.at("diagnostics").dump());
    const auto links = symbol(graph, "Diagnostic.Links.Read()").at("references");
    require(links.at(0).at("status") == "unresolved" && links.at(0).at("target") == "" &&
            links.at(1).at("status") == "ambiguous" && links.at(1).at("target") == "",
            "the incomplete artifact fabricated an edge");
    const auto derived = symbol(graph, "Diagnostic.Derived");
    require(derived.at("references").at(0).at("target") == "Diagnostic.Base.Open()" &&
            derived.at("documentation").at(0).at("text").get<std::string>().ends_with("\xf0\x9f\x9a\x80"),
            "inherited documentation or numeric XML character resolution changed");
    atomicWrite(proof / "incomplete.json", canonical(graph));

    request["select"] = Json::array({"Diagnostic.Derived"});
    const auto selected = process({compiler.string()}, request.dump(), 45s, 4U << 20);
    require(selected.exit == 0, "selected documentation protocol failed");
    const auto publicGraph = parseJson(selected.output);
    require(publicGraph.at("complete") == true && publicGraph.at("symbols").size() == 1 &&
            symbol(publicGraph, "Diagnostic.Derived").at("references").at(0).at("status") == "outside_surface",
            "selection retained unrelated diagnostics or published an unselected target");

    request["modules"].at(0)["source"] = "module Diagnostic; import Missing;";
    const auto failed = process({compiler.string()}, request.dump(), 45s, 4U << 20);
    require(failed.exit == 0, "documentation source failure did not return a graph");
    const auto failedGraph = parseJson(failed.output);
    require(failedGraph.at("protocol") == "pipelang.documentation-graph.v1" &&
            failedGraph.at("complete") == false && failedGraph.at("symbols").empty() &&
            !failedGraph.at("diagnostics").empty(), "source failure fabricated documentation facts");

    std::string repeated = "module Diagnostic;\n";
    for (int section = 0; section < 1500; ++section)
        repeated += "/// <returns>Inapplicable.</returns>\n";
    repeated += "public Record Repeated {}\n";
    request["select"] = Json::array({"Diagnostic.Repeated"});
    request["modules"].at(0)["source"] = repeated;
    const auto verbose = process({compiler.string()}, request.dump(), 45s, 4U << 20);
    require(verbose.exit == 0, "documentation diagnostics consumed the symbol query allowance");
    const auto verboseGraph = parseJson(verbose.output);
    require(verboseGraph.at("symbols").size() == 1 && verboseGraph.at("diagnostics").size() == 1500,
            "documentation diagnostics erased the otherwise queryable symbol");
}

void inheritedInterfaceContracts(const fs::path& sdk)
{
    const auto compiler = nativeExecutable(sdk / "bin/pipelang-modelc");
    std::string base = "module Interfaces;\npublic source Interface IBase {\n    pure int Read();\n}\n";
    std::string child = R"pipe(module Interfaces;
/// <summary>See <see cref="IChild.Read()"/>.</summary>
public source Interface IChild : IBase {
    pure int Write();
}
)pipe";
    const auto childOffset = child.find("Write");
    const auto baseOffset = base.find("Read");
    require(childOffset > baseOffset, "interface fixture requires aligned source names");
    base.insert(baseOffset, childOffset - baseOffset, ' ');
    auto request = Json{{"protocol", "pipelang.documentation-project.v1"},
        {"entry", "Interfaces"}, {"modules", Json::array({
            {{"name", "Interfaces"}, {"path", "Base.pipe"}, {"source", base}},
            {{"name", "Interfaces"}, {"path", "Child.pipe"}, {"source", child}}})}};
    const auto result = process({compiler.string()}, request.dump(), 45s, 4U << 20);
    require(result.exit == 0, "documentation interface transport failed");
    const auto graph = parseJson(result.output);
    require(graph.at("complete") == true &&
            symbol(graph, "Interfaces.IChild").at("references").at(0).at("target") == "Interfaces.IBase.Read()",
            "inherited interface member failed to resolve: " + result.output);

    request["protocol"] = "pipelang.native-model-analysis.v1";
    const auto semantic = process({compiler.string()}, request.dump(), 45s, 4U << 20);
    require(semantic.exit == 0, "semantic interface transport failed");
    const auto analysis = parseJson(semantic.output);
    require(analysis.at("ok") == true, "semantic interface fixture did not check");
    const auto& methods = analysis.at("methods");
    const auto inherited = std::find_if(methods.begin(), methods.end(), [](const auto& method) {
        return method.at("owner") == "Interfaces.IChild" && method.at("name") == "Read";
    });
    require(inherited != methods.end() && inherited->at("path") == "Base.pipe" &&
            inherited->at("offset") == childOffset, "inherited checker method lost its authored location");
    const auto readAliases = symbol(graph, "Interfaces.IBase.Read()").at("checked_identities");
    const auto writeAliases = symbol(graph, "Interfaces.IChild.Write()").at("checked_identities");
    require(std::find(readAliases.begin(), readAliases.end(), inherited->at("id")) != readAliases.end() &&
            std::find(writeAliases.begin(), writeAliases.end(), inherited->at("id")) == writeAliases.end(),
            "inherited checker method aliased a different declaration at the same offset");
}

void largeArtifactContract(const fs::path& sdk, const fs::path& proof)
{
    const auto project = proof / "large-project";
    std::string source = "module Large;\npublic Class Catalog {\n";
    const std::string documentation(6000, '"');
    for (int method = 0; method < 100; ++method) {
        source += "    /// <summary>" + documentation + "</summary>\n";
        source += "    public pure int Member" + std::to_string(method) + "() => 0;\n";
    }
    source += "}\n";
    atomicWrite(project / "src/Entry.pipe", source);
    const auto output = proof / "large.json";
    const auto result = emit(sdk, project, {}, output, {"Large.Catalog"});
    require(result.exit == 0 && fs::file_size(output) > (1U << 20),
            "fixture did not publish a graph larger than one byte buffer: " + result.output + result.diagnostic);
    fs::remove_all(project);
}

void outputDirectoryContract(const fs::path& proof)
{
    const auto directory = proof / "selected";
    const DocumentationOutput output(fs::weakly_canonical(directory) / "graph.json");
    output.write("selected");
#ifdef _WIN32
    require(windowsPrivateFile(directory / "graph.json"),
            "documentation staging did not preserve the owner-only Windows ACL");
#else
    const auto replacement = proof / "protected";
    const auto sharedPermissions = fs::perms::group_all | fs::perms::others_all;
    require((fs::status(directory).permissions() & sharedPermissions) == fs::perms::none &&
            (fs::status(directory / "graph.json").permissions() & sharedPermissions) == fs::perms::none,
            "documentation staging allowed permissions beyond the output owner");
    atomicWrite(replacement / "graph.json", "preserve");
    fs::rename(directory, proof / "moved");
    fs::create_directory_symlink(replacement, directory);
    bool refused = false;
    try {
        output.write("replacement");
    } catch (const std::runtime_error&) {
        refused = true;
    }
    require(refused && readFile(replacement / "graph.json", 32) == "preserve",
            "publication followed a directory substituted after validation");
    fs::remove(directory);
#endif
#ifdef __linux__
    // The estate monitor must reject unreadable directories. Exercise the
    // search-only ancestor in a private sibling of the monitored test tree,
    // then return the complete, readable fixture to the proof for accounting.
    auto pattern = (proof.parent_path().parent_path() / "pipelang-search-XXXXXX").string();
    require(::mkdtemp(pattern.data()) != nullptr, "cannot reserve documentation permission fixture");
    const fs::path searchOnly(pattern);
    try {
        const auto writable = searchOnly / "output";
        fs::create_directory(writable);
        fs::permissions(searchOnly, fs::perms::owner_exec);
        {
            const DocumentationOutput traversed(writable / "graph.json");
            traversed.write("searchable");
        }
        fs::permissions(searchOnly, fs::perms::owner_all);
        require(readFile(writable / "graph.json", 32) == "searchable",
                "documentation output needed listing permissions on an ancestor");
        fs::rename(searchOnly, proof / "search-only");
    } catch (...) {
        fs::permissions(searchOnly, fs::perms::owner_all);
        fs::remove_all(searchOnly);
        throw;
    }
#endif
}

}

void documentationContracts(const std::filesystem::path& sdk, const std::filesystem::path& proof)
{
    using namespace pipelang::tools;
    const auto project = proof / "incremental-project";
    const auto clean = proof / "clean-project";
    const auto dependency = proof / "dependency";
    const auto references = proof / "references.json";
    const auto output = proof / "graph.json";
    const auto cleanOutput = proof / "clean.json";
    writeProject(project, entrySource);
    pinDependency(dependency, references, dependencyV1);

    const auto before = emitted(sdk, project, references, output);
    const auto original = parseJson(before);
    const auto api = symbol(original, "Fixture.Api");
    const auto& edges = api.at("references");
    require(edges.size() == 3 &&
            edges.at(0).at("target") == "Contract.Tools.Choose(int)" &&
            edges.at(1).at("target") == "Contract.Tools.Echo<T>(T)" &&
            edges.at(2).at("target") == "External.Box",
            "overload, checked generic or library edge did not resolve: " + api.dump());
    require(!symbol(original, "Contract.Tools.Echo<T>(T)").at("checked_identities").empty(),
            "closed generic checker identity did not map to its authored declaration");
    require(before.find("Private text") == std::string::npos && before.find("Unreachable text") == std::string::npos &&
            before.find("Unselected public text") == std::string::npos,
            "artifact included text beyond the selected public surface");
    require(symbol(original, "Fixture.Api.Undocumented()").at("documentation").empty(),
            "undocumented symbol acquired a comment");
    writeProject(clean, entrySource);
    require(before == emitted(sdk, clean, references, cleanOutput),
            "initial clean emission differed across checkout roots");

    auto changed = std::string(entrySource);
    const auto needle = changed.find("Tools.Choose(int)");
    changed.replace(needle, std::string_view("Tools.Choose(int)").size(), "Tools.Choose(string)");
    writeProject(project, changed);
    atomicWrite(dependency / "src/External.pipe", dependencyV2);
    const auto rejected = emit(sdk, project, references, output);
    require(rejected.exit != 0 && readFile(output, 4U << 20) == before,
            "unpinned dependency mutation replaced the previously published artifact");

    pinDependency(dependency, references, dependencyV2);
    const auto incremental = emitted(sdk, project, references, output);
    writeProject(clean, changed);
    require(incremental == emitted(sdk, clean, references, cleanOutput),
            "incremental publication did not agree with clean emission after source and pin changes");
    const auto updated = parseJson(incremental);
    require(symbol(updated, "Fixture.Api").at("references").at(0).at("target") == "Contract.Tools.Choose(string)" &&
            symbol(updated, "External.Box").at("documentation").at(0).at("text") == "Updated pinned box.",
            "source or dependency documentation was stale");
    require(updated.at("provenance") != original.at("provenance"), "updated inputs kept stale provenance");

    auto invalid = changed;
    const auto reference = invalid.find("Tools.Choose(string)");
    invalid.replace(reference, std::string_view("Tools.Choose(string)").size(), "Tools.Missing");
    writeProject(project, invalid);
    const auto invalidResult = emit(sdk, project, references, output);
    require(invalidResult.exit != 0 && invalidResult.diagnostic.find("PLDOC003") != std::string::npos &&
            readFile(output, 4U << 20) == incremental, "strict publication accepted a broken link");
    const auto missing = proof / "validation-must-not-create-output";
    require(emit(sdk, project, references, missing / "graph.json").exit != 0 && !fs::exists(missing),
            "a documentation validation failure created output directories");

    diagnosticContracts(sdk, proof);
    inheritedInterfaceContracts(sdk);
    largeArtifactContract(sdk, proof);
    outputDirectoryContract(proof);
    atomicWrite(proof / "incompatible.json", R"({"protocol":"pipelang.documentation-graph.v2"})");
    fs::remove_all(project);
    fs::remove_all(clean);
    fs::remove_all(dependency);
    fs::remove(references);
}
