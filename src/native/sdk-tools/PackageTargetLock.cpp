// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "PackageTargetLock.hpp"
#include "../model-compiler/ResourceBudget.hpp"
#include "../model-compiler/syntax.hpp"

#include <cstdlib>

namespace pipelang::tools {
namespace {

using SourceInventory = std::map<std::string, const Json*>;

// Reconstruct the exact unsigned release row from the graph that was
// checked against the compiler's admitted sources. Never accept a matching
// package name without also checking its publisher, edges and inventory.
std::string releaseRow(const Json& release, const std::string& sdk)
{
    std::string edges;
    for (const auto& dependency : release.at("dependencies")) {
        if (!edges.empty())
            edges += ',';
        edges += dependency.get<std::string>();
    }
    if (edges.empty())
        edges = "-";

    std::string inventory;
    for (const auto& source : release.at("sources")) {
        if (!inventory.empty())
            inventory += ',';
        inventory += source.at("path").get<std::string>() + ":" +
            std::to_string(source.at("bytes").get<std::uint64_t>()) + ":" +
            source.at("sha256").get<std::string>();
    }
    return release.at("name").get<std::string>() + "@" + release.at("version").get<std::string>() +
        " " + release.at("publisher").get<std::string>() + " " + sdk + " " +
        release.at("descriptor_sha256").get<std::string>() + " " + edges + " " + inventory +
        " " + release.at("metadata_sha256").get<std::string>() + "\n";
}

std::string reviewedRelease(const fs::path& path, const std::string& pin)
{
    require(fs::is_regular_file(fs::symlink_status(path)), "expected a physical package release row");
    const auto bytes = readFile(path, 65536);
    require(sha256(bytes) == pin, "package release digest mismatch");
    return bytes;
}

Json publicationBinding(const Json& lock, const Json& receipt, const std::string& entry,
                        const fs::path& path, const std::string& pin)
{
    const auto row = reviewedRelease(path, pin);
    const auto sdk = lock.at("sdk_sha256").get<std::string>();
    exactHash(sdk);
    for (const auto& release : lock.at("packages")) {
        if (releaseRow(release, sdk) != row)
            continue;
        return {{"release_sha256", pin},
                {"identity", release.at("name").get<std::string>() + "@" + release.at("version").get<std::string>()},
                {"publisher", release.at("publisher")}, {"entry", entry},
                {"source_index_sha256", sha256(canonical(receipt.at("index")))}};
    }
    throw std::runtime_error("reviewed package release differs from the restored graph");
}

// Compare with the bytes already admitted by SourceProject. Reading files
// again here could compare the lock against a different source snapshot.
void checkSourceInventory(const Json& release, const std::string& id, const SourceInventory& inventory)
{
    const auto& sources = release.at("sources");
    require(sources.is_array() && !sources.empty() && sources.size() == inventory.size(),
            "package lock source membership differs for " + id);
    std::string previous;
    for (const auto& source : sources) {
        const auto path = source.at("path").get<std::string>();
        require(previous < path, "duplicate or unsorted package lock source for " + id + ": " + path);
        previous = path;
        const auto entry = inventory.find(path);
        require(entry != inventory.end(), "unknown package lock source for " + id + ": " + path);
        const auto& admitted = *entry->second;
        require(source.at("bytes").is_number_unsigned() && source.at("bytes") == admitted.at("bytes"),
                "package lock source size differs for " + id + ": " + path);
        require(source.at("sha256") == admitted.at("sha256"),
                "package lock source digest differs for " + id + ": " + path);
    }
}

// Match Format.Safe in the v1 package client. A valid unused binding is
// allowed, but every selected release must have exactly one approved owner.
std::string publisherField(const Json& value)
{
    const auto field = text(value, "package publisher binding", 128);
    constexpr auto allowed = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-";
    require(!field.empty() && field.front() != '.' && field.front() != '-' &&
            field.find_first_not_of(allowed) == std::string::npos, "invalid package publisher binding");
    return field;
}

std::map<std::string, std::string> publisherBindings(const Json& manifest)
{
    require(manifest.contains("publishers") && manifest.at("publishers").is_array(),
            "missing package publisher bindings");
    std::map<std::string, std::string> publishers;
    for (const auto& binding : manifest.at("publishers")) {
        exactObject(binding, {"name", "publisher"}, {}, "package publisher binding");
        const auto name = publisherField(binding.at("name"));
        const auto owner = publisherField(binding.at("publisher"));
        require(publishers.emplace(name, owner).second, "duplicate package publisher binding for " + name);
    }
    return publishers;
}

// A portable target lock can move between hosts. Check the machine-local
// restore separately, without incorporating the host into the target lock.
void checkRestoredHost(const fs::path& root, const SourceLibrarySdk& sdk,
                       const std::string& projectHash, const std::string& lockHash,
                       const std::string& sourceHash, std::map<fs::path, std::string>& inputs)
{
    auto manifest = sdk.manifest;
#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__)
    const auto directory = executablePath().parent_path();
    if (directory.filename() == "native-application" && directory.parent_path().filename() == "pipelang-model")
        manifest = directory.parent_path() / "sdk-manifest.json";
#endif
    // A standalone build-tree compiler may have no installed SDK.
    if (manifest.empty())
        return;

    const auto hostHash = sha256(readFile(manifest, 16U << 20));
    inputs.emplace(manifest, hostHash);
    if (!sdk.manifest.empty()) {
        require(sdk.manifestHash == hostHash, "package SDK differs from the installed compiler host");
        if (sdk.manifest != manifest) {
            require(sha256(readFile(sdk.manifest, 16U << 20)) == hostHash,
                    "package SDK manifest checksum mismatch");
            inputs.emplace(sdk.manifest, hostHash);
        }
    }

    const auto binding = root / "pipelang.host.json";
    if (!fs::exists(fs::symlink_status(binding))) {
        require(sourceHash == hostHash, "package restore needs a matching host binding");
        inputs.emplace(binding, std::string{});
        return;
    }

    const auto bytes = readFile(binding, 65536);
    const auto pins = parseJson(bytes, 65536);
    exactObject(pins, {"protocol", "project_sha256", "lock_sha256", "source_sdk_sha256", "host_sdk_sha256"},
                {}, "package host binding");
    require(pins.at("protocol") == "pipelang.packages.host.v1" &&
            pins.at("project_sha256") == projectHash && pins.at("lock_sha256") == lockHash &&
            pins.at("source_sdk_sha256") == sourceHash, "package host binding differs from project or lock");
    require(pins.at("host_sdk_sha256") == hostHash, "package host binding differs from installed SDK");
    inputs.emplace(binding, sha256(bytes));
}

using LocalSnapshots = std::map<std::string, Json>;

// Only the managed development restore can substitute library bytes.
// The release identity, publisher and dependency edges remain locked.
LocalSnapshots readLocalSnapshots(const fs::path& root, const Json& manifest,
                                  const std::string& projectHash, const std::string& lockHash,
                                  std::map<fs::path, std::string>& inputs)
{
    for (const auto* marker : {"CI", "GITHUB_ACTIONS", "GITLAB_CI", "TF_BUILD", "BUILD_BUILDID", "JENKINS_URL"})
        require(std::getenv(marker) == nullptr, "local package restore forbidden in CI");

    const auto read = [&](const fs::path& path) {
        constexpr std::size_t limit = 65536;
        const auto bytes = readFile(path, limit);
        inputs.emplace(path, sha256(bytes));
        return parseJson(bytes, limit);
    };
    const auto selection = read(root / "pipelang.local.json");
    const auto receipt = read(root / ".pipelang/local/restore/install.receipt.json");
    require(selection.at("protocol") == "pipelang.packages.local.v1" &&
            receipt.at("protocol") == "pipelang.packages.local-receipt.v1" &&
            receipt.at("lock_sha256") == lockHash, "local package receipt differs from lock");
    const auto& host = receipt.at("host_sdk_sha256");
    exactHash(text(host, "local restore SDK", 64));
    const auto binding = root / "pipelang.host.json";
    if (fs::exists(fs::symlink_status(binding))) {
        const auto pins = read(binding);
        require(pins.at("protocol") == "pipelang.packages.host.v1" &&
                pins.at("project_sha256") == projectHash && pins.at("lock_sha256") == lockHash &&
                pins.at("source_sdk_sha256") == manifest.at("sdk_sha256") &&
                pins.at("host_sdk_sha256") == host, "local package host binding differs");
    } else {
        require(host == manifest.at("sdk_sha256"), "local package restore needs a matching host binding");
        inputs.emplace(binding, std::string{});
    }

    const auto& selected = selection.at("overrides");
    const auto& snapshots = receipt.at("overrides");
    require(selected.is_array() && !selected.empty() && snapshots.is_array() &&
            snapshots.size() == selected.size(), "local package selection differs from restore");
    LocalSnapshots result;
    for (std::size_t index = 0; index < selected.size(); ++index) {
        const auto& item = selected.at(index);
        const auto& snapshot = snapshots.at(index);
        const auto id = text(item.at("identity"), "local package identity", 512);
        const auto path = fs::canonical(root / text(item.at("path"), "local package path", 4096));
        require(snapshot.at("identity") == id && snapshot.at("locked_publisher") == item.at("publisher") &&
                snapshot.at("path") == path.generic_string(), "local package selection differs for " + id);
        require(result.emplace(id, snapshot).second, "duplicate local package selection " + id);
    }
    return result;
}

Json bindLibraries(const Json& manifest, const Json& lock, const Json& receipt,
                   LocalSnapshots snapshots, const fs::path& restore)
{
    const auto publishers = publisherBindings(manifest);
    const auto& packages = lock.at("packages");
    require(packages.is_array() && packages.size() <= models::resourceBudget().indexedFiles,
            "invalid package target lock release count");
    std::map<std::string, const Json*> releases;
    std::set<std::string> required;
    // The v1 resolver emits dependencies before each dependent. Checking
    // that order rejects both cycles and references to absent versions.
    const auto addEdges = [&](const Json& edges) {
        require(edges.is_array(), "invalid package target lock dependency list");
        for (const auto& edge : edges) {
            const auto id = text(edge, "package dependency", 512);
            require(releases.contains(id), "unresolved package target lock dependency " + id);
            required.insert(id);
        }
    };
    for (const auto& release : packages) {
        addEdges(release.at("dependencies"));
        const auto name = text(release.at("name"), "package name", 128);
        const auto id = name + "@" + text(release.at("version"), "package version", 128);
        const auto publisher = publishers.find(name);
        require(publisher != publishers.end(), "missing package publisher binding for " + id);
        require(release.at("publisher") == publisher->second, "package publisher differs from project for " + id);
        require(releases.emplace(id, &release).second, "duplicate package target lock release " + id);
    }
    addEdges(lock.at("dependencies"));
    require(required.size() == releases.size(), "unreachable release in package target lock");

    std::set<std::string> sdkImports;
    if (manifest.contains("sdk_imports") && !manifest.at("sdk_imports").is_null()) {
        const auto& imports = manifest.at("sdk_imports").at("libraries");
        require(imports.is_array(), "invalid package SDK import list");
        for (const auto& name : imports)
            require(sdkImports.insert(text(name, "SDK library", 256)).second, "duplicate package SDK import");
    }
    std::map<std::string, SourceInventory> inventories;
    constexpr std::string_view prefix = "libraries/";
    for (const auto& item : receipt.at("index")) {
        const auto& path = item.at("path").get_ref<const std::string&>();
        if (!path.starts_with(prefix))
            continue;
        const auto separator = path.find('/', prefix.size());
        require(separator != std::string::npos, "invalid library source identity: " + path);
        const auto name = path.substr(prefix.size(), separator - prefix.size());
        require(inventories[name].emplace(path.substr(separator + 1), &item).second,
                "duplicate library source identity: " + path);
    }

    Json result = Json::array();
    for (const auto& library : receipt.at("source_libraries")) {
        const auto name = library.at("name").get<std::string>();
        const auto id = name + "@" + library.at("version").get<std::string>();
        Json identity = {{"identity", id}, {"descriptor_sha256", library.at("descriptor_sha256")}};
        if (library.contains("sdk_manifest_sha256")) {
            require(sdkImports.erase(name) == 1, "undeclared restored SDK library: " + name);
            identity["sdk_manifest_sha256"] = library.at("sdk_manifest_sha256");
        } else {
            const auto found = releases.find(id);
            require(found != releases.end(), "restored library absent from package lock: " + id);
            const auto& release = *found->second;
            const auto local = snapshots.find(id);
            if (local == snapshots.end()) {
                require(release.at("descriptor_sha256") == library.at("descriptor_sha256"),
                        "restored descriptor differs from package lock: " + id);
                checkSourceInventory(release, id, inventories[name]);
            } else {
                const auto& snapshot = local->second;
                require(snapshot.at("locked_publisher") == release.at("publisher") &&
                        snapshot.at("locked_descriptor_sha256") == release.at("descriptor_sha256") &&
                        snapshot.at("local_descriptor_sha256") == library.at("descriptor_sha256") &&
                        library.at("root") == (restore / "sources" / name).generic_string() &&
                        library.at("source_root") == "src" &&
                        library.at("descriptor") == "library.json", "local package snapshot differs for " + id);
                snapshots.erase(local);
            }
            identity["publisher"] = text(release.at("publisher"), "package publisher", 256);
            releases.erase(found);
        }
        result.push_back(std::move(identity));
    }
    require(snapshots.empty(), "local package override absent from restored graph");
    if (!releases.empty())
        throw std::runtime_error("missing restored package: " + releases.begin()->first);
    if (!sdkImports.empty())
        throw std::runtime_error("missing restored SDK library: " + *sdkImports.begin());
    return result;
}

// SourceProject uses stable virtual paths for library and project sources.
// Module names alone cannot identify a package with multiple modules.
std::string sourceOwner(const models::ModuleSource& fragment)
{
    if (fragment.path.starts_with("project/"))
        return {};
    constexpr std::string_view prefix = "libraries/";
    const auto end = fragment.path.find('/', prefix.size());
    require(fragment.path.starts_with(prefix) && end != std::string::npos && end > prefix.size(),
            "missing package source identity: " + fragment.path);
    return fragment.path.substr(prefix.size(), end - prefix.size());
}

bool hasPackageMetadata(const fs::path& root)
{
    // A dangling link is still an authored input. Never silently treat a
    // broken package selection as a standalone library project.
    return fs::exists(fs::symlink_status(root / "pipelang.json")) ||
        fs::exists(fs::symlink_status(root / "pipelang.lock.json"));
}

using PublisherImports = std::map<std::string, std::set<std::string>>;

// Qualify each publisher-relative path with the authenticated release
// identity. One publisher cannot declare operations for another library.
void appendPublisherOperations(const Json& release, const Json& document, Json& operations)
{
    const auto name = release.at("name").get<std::string>();
    const auto effects = parseJson(text(document.at("effects_text"), "publisher effects", 65536), 65536);
    exactObject(effects, {"operations"}, {}, "publisher effects");
    require(effects.at("operations").is_array(), "invalid publisher operation list for " + name);
    std::map<std::string, std::uint64_t> sizes;
    for (const auto& source : release.at("sources")) {
        require(source.at("bytes").is_number_unsigned(), "invalid publisher source size for " + name);
        sizes.emplace(source.at("path").get<std::string>(), source.at("bytes").get<std::uint64_t>());
    }
    for (const auto& row : effects.at("operations")) {
        exactObject(row, {"source", "offset", "method", "requires"}, {}, "publisher operation");
        const auto source = text(row.at("source"), "publisher source", 4096);
        const auto& offset = row.at("offset");
        require(sizes.contains(source) && offset.is_number_unsigned() &&
                offset.get<std::uint64_t>() < sizes.at(source),
                "publisher operation outside locked source for " + name + ": " + source);
        auto qualified = row;
        qualified["source"] = "libraries/" + name + "/" + source;
        qualified["descriptor_sha256"] = release.at("descriptor_sha256");
        operations.push_back(std::move(qualified));
    }
}

PublisherImports readPublisherImports(const fs::path& directory, const Json& lock,
                                      const std::set<std::string>& selected,
                                      std::map<fs::path, std::string>& inputs, Json& operations)
{
    PublisherImports result;
    operations = Json::array();
    auto remaining = models::resourceBudget().indexedBytes;
    for (const auto& release : lock.at("packages")) {
        const auto name = release.at("name").get<std::string>();
        const auto id = name + "@" + release.at("version").get<std::string>();
        require(release.contains("metadata_sha256"), "missing publisher metadata for " + id);
        const auto digest = text(release.at("metadata_sha256"), "publisher metadata digest", 64);
        exactHash(digest);
        const auto path = directory / ("publisher-" + digest + ".json");
        require(fs::is_regular_file(fs::symlink_status(path)), "missing publisher metadata for " + id);
        const auto bytes = readFile(path, std::min<std::size_t>(65536, remaining));
        require(sha256(bytes) == digest, "publisher metadata digest mismatch for " + id);
        remaining -= bytes.size();
        const auto document = parseJson(bytes, 65536);
        exactObject(document, {"protocol", "package", "readme_text", "sdk_imports", "effects_text"}, {},
                    "publisher metadata");
        const auto& package = document.at("package");
        require(document.at("protocol") == "pipelang.release-metadata.v2" &&
                package.at("name") == name && package.at("version") == release.at("version"),
                "publisher metadata identity mismatch for " + id);
        const auto& imports = document.at("sdk_imports");
        exactObject(imports, {"libraries"}, {}, "publisher SDK imports");
        const auto& libraries = imports.at("libraries");
        require(libraries.is_array(), "invalid publisher SDK imports for " + id);
        auto& declared = result[name];
        for (const auto& value : libraries) {
            const auto library = text(value, "publisher SDK library", 256);
            require(library.starts_with("PipeLang.") && selected.contains(library),
                    "missing publisher SDK selection: " + id + " -> " + library);
            require(declared.insert(library).second, "duplicate publisher SDK import for " + id);
        }
        appendPublisherOperations(release, document, operations);
        inputs.emplace(path, digest);
    }
    return result;
}

void checkDeclaredImports(const SourceProject& project, const Json& lock, const Json& libraries,
                          bool checksSdkImports, const fs::path& publisherDirectory,
                          std::map<fs::path, std::string>& publisherInputs, Json& operations)
{
    std::map<std::string, std::string> identities;
    std::set<std::string> sdkLibraries;
    for (const auto& library : libraries) {
        const auto id = library.at("identity").get<std::string>();
        const auto name = id.substr(0, id.find('@'));
        require(identities.emplace(name, id).second, "ambiguous package library identity: " + name);
        if (library.contains("sdk_manifest_sha256"))
            sdkLibraries.insert(name);
    }

    PublisherImports publisherImports;
    if (!publisherDirectory.empty())
        publisherImports = readPublisherImports(publisherDirectory, lock, sdkLibraries, publisherInputs, operations);

    // The empty owner denotes the application. Keep the dependencies
    // of each release separate even if the app restores both as roots.
    std::map<std::string, std::set<std::string>> dependencies;
    for (const auto& edge : lock.at("dependencies"))
        dependencies[""].insert(edge.get<std::string>());
    for (const auto& release : lock.at("packages")) {
        auto& declared = dependencies[release.at("name").get<std::string>()];
        for (const auto& edge : release.at("dependencies"))
            declared.insert(edge.get<std::string>());
    }

    std::map<std::string, std::string> owners;
    for (const auto& fragment : project.modules()) {
        const auto owner = sourceOwner(fragment);
        const auto [existing, inserted] = owners.emplace(fragment.name, owner);
        require(inserted || existing->second == owner, "ambiguous module owner: " + fragment.name);
    }
    for (const auto& fragment : project.modules()) {
        const auto& owner = owners.at(fragment.name);
        const auto header = models::parseModuleHeader(fragment.source);
        for (std::size_t index = 0; index < header.imports.size(); ++index) {
            const auto& imported = owners.at(header.imports[index]);
            if (owner == imported)
                continue;
            if (sdkLibraries.contains(imported)) {
                if (!publisherDirectory.empty() && !owner.empty() && !sdkLibraries.contains(owner) &&
                    !publisherImports.at(owner).contains(imported))
                    throw std::runtime_error(fragment.path + " at offset " +
                        std::to_string(header.importOffsets.at(index)) + ": undeclared publisher SDK import " +
                        identities.at(owner) + " -> " + imported);
                // Project SDK selections and SDK-internal imports already
                // have manifest pins. An external release needs its own
                // import witness, checked by PackageEffects before emission.
                if (publisherDirectory.empty() && !owner.empty() && !sdkLibraries.contains(owner) && !checksSdkImports)
                    throw std::runtime_error(fragment.path + " at offset " +
                        std::to_string(header.importOffsets.at(index)) + ": package SDK import " +
                        identities.at(owner) + " -> " + header.imports[index] +
                        " requires pinned --package-effects");
                continue;
            }
            if (!imported.empty() && dependencies[owner].contains(identities.at(imported)))
                continue;

            const auto from = owner.empty() ? "project" : identities.at(owner);
            const auto to = imported.empty() ? "project" : identities.at(imported);
            throw std::runtime_error(fragment.path + " at offset " + std::to_string(header.importOffsets.at(index)) +
                                     ": undeclared package import " + from + " -> " + to);
        }
    }
}

}

PackageTargetLock::PackageTargetLock(Arguments& arguments, const fs::path& root, const std::string& targetDigest,
                                     const std::string& providerDigest)
    : root_(root), targetDigest_(targetDigest), providerDigest_(providerDigest),
      print_(arguments.flag("--print-package-target-lock"))
{
    const auto paths = arguments.repeated("--package-target-lock");
    const auto pins = arguments.repeated("--package-target-lock-sha256");
    const auto releases = arguments.repeated("--package-release");
    const auto hashes = arguments.repeated("--package-release-sha256");
    if (!releases.empty() || !hashes.empty()) {
        require(releases.size() == 1 && !releases.front().empty() && hashes.size() == 1,
                "select one --package-release and --package-release-sha256 together");
        require(print_ || !paths.empty(), "package release qualification requires a target lock");
        exactHash(hashes.front());
        releasePath_ = fs::absolute(releases.front());
        releasePin_ = hashes.front();
    }
    if (!print_ && paths.empty() && pins.empty())
        return;
    require(!root.empty() && !targetDigest.empty(),
        "package target lock requires --project-root and a pinned --target-description");
    if (print_) {
        require(paths.empty() && pins.empty(), "cannot print and consume a package target lock together");
        return;
    }
    require(paths.size() == 1 && pins.size() == 1,
        "select one --package-target-lock and --package-target-lock-sha256 together");
    exactHash(pins.front());
    path_ = paths.front();
    pin_ = pins.front();
}

void PackageTargetLock::admit(const SourceProject& project, const fs::path& references,
                              const std::string& effectsDigest, bool printingEffects,
                              bool fullCoverage, const PackageEntryContract& contract,
                              const SourceLibrarySdk& sdk, const fs::path& linker)
{
    const bool companion = print_ || !path_.empty();
    const bool checkedScalar = contract.mode == "checked-scalar-v1";
    if (!companion && references.empty())
        return;
    if (checkedScalar)
        require(releasePath_.empty(), "checked scalar objects cannot qualify an executable package release");
    const auto projectRoot = fs::canonical(root_);
    const auto localRestore = projectRoot / ".pipelang/local/restore";
    const bool local = !references.empty() &&
        fs::absolute(references).lexically_normal() == localRestore / "references.json";
    if (!companion) {
        const auto installed = root_ / ".pipelang" / "references.json";
        if (!local && !hasPackageMetadata(root_) && fs::weakly_canonical(references) != fs::weakly_canonical(installed)) {
            standaloneLibraries_ = true;
            return;
        }
    }
    require(fs::is_regular_file(root_ / "pipelang.json") && fs::is_regular_file(root_ / "pipelang.lock.json"),
            "restored source libraries require pipelang.json and pipelang.lock.json");
    const auto& budget = models::resourceBudget();
    const auto projectBytes = readFile(root_ / "pipelang.json", budget.indexedBytes);
    const auto lockBytes = readFile(root_ / "pipelang.lock.json", budget.indexedBytes - projectBytes.size());
    const auto manifest = parseJson(projectBytes, budget.indexedBytes);
    const auto lock = parseJson(lockBytes, budget.indexedBytes);
    const bool requirePublisher = manifest.at("protocol") == "pipelang.packages.v2";
    if (!releasePath_.empty()) {
        require(requirePublisher, "package release qualification requires publisher declarations");
        require(fullCoverage, "package release qualification requires --require-package-effects-coverage");
    }
    require((requirePublisher || manifest.at("protocol") == "pipelang.packages.v1") &&
            lock.at("protocol") == "pipelang.packages.lock.v1", "unsupported package target lock inputs");
    require(manifest.at("registry") == lock.at("registry") && manifest.at("sdk_sha256") == lock.at("sdk_sha256") &&
            manifest.at("dependencies") == lock.at("dependencies"), "package target lock project and graph disagree");

    projectHash_ = sha256(projectBytes);
    lockHash_ = sha256(lockBytes);
    const auto receipt = project.receipt();
    require(receipt.contains("source_libraries"), "package target lock needs restored source libraries");
    LocalSnapshots snapshots;
    if (local && !companion)
        snapshots = readLocalSnapshots(projectRoot, manifest, projectHash_, lockHash_, localInputs_);
    checkRestoredHost(projectRoot, sdk, projectHash_, lockHash_, manifest.at("sdk_sha256"), hostInputs_);
    const auto libraries = bindLibraries(manifest, lock, receipt, std::move(snapshots), localRestore);
    require(!local || !companion, "local package restore cannot qualify a release target lock");
    // Discovery may report SDK imports before declarations exist. It
    // cannot mint or replay a companion as evidence of those declarations.
    const auto publisherDirectory = requirePublisher ? fs::absolute(references).parent_path() : fs::path{};
    checkDeclaredImports(project, lock, libraries, !effectsDigest.empty() || (printingEffects && !companion),
                         publisherDirectory, publisherInputs_, publisherOperations_);
    if (checkedScalar && !printingEffects)
        require(!effectsDigest.empty() || !publisherOperations_.is_null(),
                "checked scalar packages require pinned effects or publisher declarations");
    if (!companion)
        return;
    if (!providerDigest_.empty())
        exactHash(providerDigest_);
    Json binding = {
        {"protocol", "pipelang.package-target-lock.v5"},
        {"entry", contract.entry},
        {"source_index_sha256", sha256(canonical(receipt.at("index")))},
        {"full_effects_coverage", fullCoverage},
        {"project_sha256", projectHash_},
        {"package_lock_sha256", lockHash_},
        {"target_description_sha256", targetDigest_},
        {"native_dependencies_sha256", providerDigest_.empty() ? Json(nullptr) : Json(providerDigest_)},
        {"libraries", libraries}
    };
    if (contract.mode == "hosted") {
        binding["host_interface"] = {
            {"symbol", contract.symbol},
            {"methods", contract.methods},
            {"model_exports", contract.modelExports},
            {"constructor", contract.constructor},
            {"composition", contract.composition},
            {"snapshot", contract.snapshot},
            {"multiple_tasks", contract.multipleTasks},
            {"object_references", contract.objectReferences}
        };
    } else if (contract.mode == "numeric") {
        binding["numeric_symbol"] = contract.symbol;
    }
    if (contract.activeHostFloating)
        binding["numeric_environment"] = "active-host";
    if (contract.processEntry)
        binding["process_entry"] = true;
    if (!effectsDigest.empty())
        binding["package_effects_sha256"] = effectsDigest;
    if (checkedScalar) {
        binding["protocol"] = "pipelang.package-target-lock.v3";
        binding["entry_abi"] = "checked-scalar-v1";
    } else if (linker.empty()) {
        binding["object_mode"] = contract.mode;
    }
    if (!linker.empty()) {
        // LLD selects the driver from the invoked name. Hash the resolved
        // executable but keep machine-local installation paths out of the lock.
        linker_ = nativeExecutable(linker);
        require(linker_.is_absolute(), "package linker must be an absolute path");
        linkerDigest_ = fileHash(fs::canonical(linker_));
        binding["protocol"] = "pipelang.package-target-lock.v4";
        binding["linker"] = {
            {"name", linker_.filename().string()},
            {"sha256", linkerDigest_}
        };
    }
    if (!releasePath_.empty()) {
        binding["protocol"] = "pipelang.package-release-qualification.v1";
        binding["qualification"] = publicationBinding(lock, receipt, contract.entry, releasePath_, releasePin_);
    }
    document_ = canonical(binding);
    require(document_.size() <= budget.outputBytes, "package target lock exceeds output_bytes");
    if (!print_) {
        const auto bytes = readFile(path_, budget.outputBytes);
        require(sha256(bytes) == pin_, "package target lock SHA-256 mismatch");
        require(document_ == bytes, "package target lock does not match target, provider or resolved dependencies");
    }
}

void PackageTargetLock::checkOutput(const fs::path& output, const fs::path& description) const
{
    if (output.empty())
        return;
    const auto destination = fs::weakly_canonical(fs::absolute(output));
    if (!localInputs_.empty())
        require(destination.parent_path() == fs::canonical(root_) / ".pipelang/local/bin",
                "local package outputs must stay under .pipelang/local/bin");
    const auto protect = [&](const fs::path& input) {
        require(destination != fs::weakly_canonical(fs::absolute(input)),
                "native output cannot overwrite a target input: " + input.string());
    };
    if (!linker_.empty())
        protect(linker_);
    if (!description.empty())
        protect(description);
    if (!releasePath_.empty())
        protect(releasePath_);
    for (const auto& input : hostInputs_)
        protect(input.first);
    for (const auto& input : publisherInputs_)
        protect(input.first);
    if (!root_.empty()) {
        protect(root_ / "pipelang.json");
        protect(root_ / "pipelang.lock.json");
        if (!path_.empty())
            protect(path_);
    }
}

void PackageTargetLock::verifyLinker() const
{
    if (!linker_.empty())
        require(fileHash(fs::canonical(linker_)) == linkerDigest_,
                "package linker changed during compilation");
}

void PackageTargetLock::verifyUnchanged() const
{
    verifyLinker();
    if (standaloneLibraries_)
        require(!hasPackageMetadata(root_), "package metadata appeared during compilation");
    if (projectHash_.empty())
        return;
    if (!releasePath_.empty())
        reviewedRelease(releasePath_, releasePin_);
    for (const auto& [path, digest] : publisherInputs_)
        require(fs::is_regular_file(fs::symlink_status(path)) && sha256(readFile(path, 65536)) == digest,
                "publisher metadata changed during compilation");
    for (const auto& [path, digest] : hostInputs_) {
        if (digest.empty()) {
            require(!fs::exists(fs::symlink_status(path)), "package host binding appeared during compilation");
        } else {
            const auto limit = path.filename() == "pipelang.host.json" ? 65536U : 16U << 20;
            require(sha256(readFile(path, limit)) == digest, "package host metadata changed during compilation");
        }
    }
    for (const auto& [path, digest] : localInputs_) {
        if (digest.empty())
            require(!fs::exists(fs::symlink_status(path)), "local package host binding appeared during compilation");
        else
            require(sha256(readFile(path, 65536)) == digest, "local package metadata changed during compilation");
    }
    const auto& budget = models::resourceBudget();
    const auto project = readFile(root_ / "pipelang.json", budget.indexedBytes);
    require(sha256(project) == projectHash_ &&
            sha256(readFile(root_ / "pipelang.lock.json", budget.indexedBytes - project.size())) == lockHash_,
            "package project or dependency lock changed during compilation");
    if (!path_.empty())
        require(readFile(path_, budget.outputBytes) == document_, "package target lock changed during compilation");
}

std::string_view PackageTargetLock::output() const
{
    if (print_)
        return document_;
    return {};
}

}
