// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "PackageEffects.hpp"
#include "TargetCapabilities.hpp"
#include "../ResourceBudget.hpp"
#include "../syntax.hpp"

namespace pipelang::models::native_ir {
namespace {

std::string_view libraryOf(std::string_view source)
{
    constexpr std::string_view prefix = "libraries/";
    if (!source.starts_with(prefix))
        return {};
    source.remove_prefix(prefix.size());
    const auto slash = source.find('/');
    tools::require(slash != std::string_view::npos && slash > 0, "invalid package source identity");
    return source.substr(0, slash);
}

std::string boundaryPath(const ScalarFunction& boundary, const PackageEffects::Parents& parents)
{
    std::vector<const ScalarFunction*> prefix;
    for (auto* caller = parents.at(&boundary); caller; caller = parents.at(caller))
        prefix.push_back(caller);

    std::string path;
    for (auto step = prefix.rbegin(); step != prefix.rend(); ++step)
        path += (*step)->name + " -> ";
    path += boundary.name;
    return path;
}

[[noreturn]] void rejectBoundary(const ScalarFunction& function, std::string_view target,
                                 const PackageEffects::Parents& parents, const std::string& reason)
{
    const auto message = "target " + std::string(target) + " package operation " + function.name +
                         " " + reason + " on path " + boundaryPath(function, parents);
    Diagnostic diagnostic(message, function.offset);
    diagnostic.path = function.sourceFile;
    throw diagnostic;
}

using MethodOffsets = std::map<std::string, std::set<std::size_t>>;
// Admission precedes call graph construction. Follow imports only on the
// failure path so even a method with no callers has a dependency witness.
std::string importPath(const tools::SourceProject& project, std::string_view source)
{
    std::map<std::string, std::vector<const ModuleSource*>> fragments;
    std::string destination;
    for (const auto& fragment : project.modules()) {
        fragments[fragment.name].push_back(&fragment);
        if (fragment.path == source)
            destination = fragment.name;
    }
    if (destination.empty())
        return {};

    const auto& entry = project.entryModule();
    std::vector<std::string> queue{entry};
    std::map<std::string, std::string> parent{{entry, {}}};
    for (std::size_t index = 0; index < queue.size() && !parent.contains(destination); ++index) {
        const auto current = queue[index];
        for (const auto* fragment : fragments.at(current)) {
            const auto header = parseModuleHeader(fragment->source);
            for (const auto& dependency : header.imports) {
                if (parent.emplace(dependency, current).second)
                    queue.push_back(dependency);
            }
        }
    }
    if (!parent.contains(destination))
        return {};

    std::vector<std::string> path;
    for (auto module = destination; !module.empty(); module = parent.at(module))
        path.push_back(module);
    std::string result;
    for (auto step = path.rbegin(); step != path.rend(); ++step) {
        if (!result.empty())
            result += " -> ";
        result += *step;
    }
    return result;
}


// The v1 registry only records SDK selection on the consuming project.
// Bind each ordinary library's own imports to both reviewed descriptors.
// SDK internals are already bound together by the installed manifest.
tools::Json packageSdkImports(const tools::SourceProject& project, const tools::Json& libraries)
{
    std::map<std::string_view, const tools::Json*> descriptors;
    std::set<std::string_view> sdk;
    for (const auto& library : libraries) {
        const auto& name = library.at("name").get_ref<const std::string&>();
        descriptors.emplace(name, &library.at("descriptor_sha256"));
        if (library.contains("sdk_manifest_sha256"))
            sdk.insert(name);
    }
    if (sdk.empty())
        return tools::Json::array();

    std::map<std::string, std::string_view> owners;
    for (const auto& fragment : project.modules()) {
        const auto owner = libraryOf(fragment.path);
        const auto [existing, inserted] = owners.emplace(fragment.name, owner);
        tools::require(inserted || existing->second == owner, "ambiguous module owner: " + fragment.name);
    }

    tools::Json imports = tools::Json::array();
    std::size_t used = 0;
    for (const auto& fragment : project.modules()) {
        const auto owner = libraryOf(fragment.path);
        if (owner.empty() || sdk.contains(owner))
            continue;
        const auto header = parseModuleHeader(fragment.source);
        for (std::size_t index = 0; index < header.imports.size(); ++index) {
            const auto& module = header.imports[index];
            const auto imported = owners.at(module);
            if (!sdk.contains(imported))
                continue;
            tools::Json row = {
                {"source", fragment.path}, {"offset", header.importOffsets.at(index)},
                {"descriptor_sha256", *descriptors.at(owner)}, {"module", module},
                {"sdk_library", std::string(imported)}, {"sdk_descriptor_sha256", *descriptors.at(imported)}
            };
            const auto bytes = row.dump().size() + 1;
            tools::require(!budgetExceeded(used, bytes, resourceBudget().indexedBytes),
                           "package SDK imports exceed indexed_bytes");
            used += bytes;
            imports.push_back(std::move(row));
        }
    }
    return imports;
}

void checkSdkImports(const tools::Json& document, const tools::Json& observed)
{
    const bool legacy = document.at("protocol") == "pipelang.package-effects.v1";
    tools::require(legacy || document.at("protocol") == "pipelang.package-effects.v2",
                   "unsupported package effects protocol");
    if (legacy) {
        tools::exactObject(document, {"protocol", "operations"}, {}, "package effects");
    } else {
        tools::exactObject(document, {"protocol", "operations", "sdk_imports"}, {}, "package effects");
        tools::require(document.at("sdk_imports").is_array(), "package SDK imports must be an array");
    }

    const auto empty = tools::Json::array();
    const auto& declared = legacy ? empty : document.at("sdk_imports");
    for (std::size_t index = 0; index < observed.size(); ++index) {
        const auto& row = observed.at(index);
        if (index < declared.size() && declared.at(index) == row && declared.at(index).at("offset").is_number_unsigned())
            continue;
        Diagnostic diagnostic("missing or mismatched package SDK import " + row.at("module").get<std::string>(),
                              row.at("offset").get<std::size_t>());
        diagnostic.path = row.at("source").get<std::string>();
        throw diagnostic;
    }
    tools::require(declared.size() == observed.size(), "unexpected package SDK import declaration");
}

void checkPublicMethods(const tools::SourceProject& project, const tools::Json& receipt,
                        const MethodOffsets& declared)
{
    // A selected SDK library can contain modules unused by the package.
    // Its membership is pinned by the SDK, not by the publisher's release.
    std::set<std::string, std::less<>> sdkLibraries;
    for (const auto& library : receipt.at("source_libraries")) {
        if (library.contains("sdk_manifest_sha256"))
            sdkLibraries.insert(library.at("name").get<std::string>());
    }
    const auto isPackageSource = [&](std::string_view path) {
        const auto owner = libraryOf(path);
        return !owner.empty() && !sdkLibraries.contains(owner);
    };
    std::set<std::string> imported;
    for (const auto& source : project.modules()) {
        if (!isPackageSource(source.path))
            continue;
        imported.insert(source.path);
        const auto file = declared.find(source.path);

        // Closed lowering can discard unused generic methods. Inspect the
        // authored definitions before matching their concrete witnesses.
        const auto authored = parse(source.source, true, 32, true);
        for (const auto& type : authored.declarations) {
            if (type.kind == "Interface")
                continue;
            for (const auto& method : type.methods) {
                if (!method.visible)
                    continue;
                if (file != declared.end() && file->second.contains(method.offset))
                    continue;
                Diagnostic diagnostic("uncovered public package method " + source.name + "." +
                                      type.name + "." + method.name, method.offset);
                diagnostic.path = source.path;
                throw diagnostic;
            }
        }
    }
    for (const auto& item : receipt.at("index")) {
        const auto path = item.at("path").get<std::string>();
        if (isPackageSource(path) && path.ends_with(".pipe") && !imported.contains(path))
            throw std::runtime_error("qualification entry does not import package source " + path);
    }
}

}

PackageEffects::PackageEffects(tools::Arguments& arguments, bool projectBuild, bool printingLock)
    : print_(arguments.flag("--print-package-effects")),
      requireCoverage_(arguments.flag("--require-package-effects-coverage"))
{
    const auto paths = arguments.repeated("--package-effects");
    const auto hashes = arguments.repeated("--package-effects-sha256");
    tools::require(!requireCoverage_ || (!print_ && projectBuild),
        "--require-package-effects-coverage needs pinned declarations");
    if (!print_ && paths.empty() && hashes.empty())
        return;
    tools::require(projectBuild, "package effects require a native IR project with source libraries");
    if (print_) {
        tools::require(!printingLock && paths.empty() && hashes.empty(),
            "print package effects separately from printing a lock or checking declarations");
        return;
    }
    tools::require(paths.size() == 1 && hashes.size() == 1,
        "select one --package-effects and --package-effects-sha256 together");
    tools::exactHash(hashes.front());
    path_ = paths.front();
    digest_ = hashes.front();
}

void PackageEffects::checkOutput(const tools::fs::path& destination) const
{
    if (!destination.empty() && !path_.empty())
        tools::require(tools::fs::weakly_canonical(tools::fs::absolute(destination)) !=
                       tools::fs::weakly_canonical(tools::fs::absolute(path_)),
                       "native output cannot overwrite package effects");
}

void PackageEffects::admit(const tools::SourceProject& project, const tools::Json& publisherOperations,
                           std::string_view target)
{
    publisherBound_ = !publisherOperations.is_null();
    tools::require(!requireCoverage_ || publisherBound_ || !path_.empty(),
                   "--require-package-effects-coverage needs pinned declarations");
    if (!active())
        return;
    const auto receipt = project.receipt();
    tools::require(receipt.contains("source_libraries"), "package effects require restored source libraries");
    for (const auto& library : receipt.at("source_libraries")) {
        const auto name = library.at("name").get<std::string>();
        descriptors_.emplace(name, library.at("descriptor_sha256").get<std::string>());
        if (publisherBound_ && library.contains("sdk_manifest_sha256"))
            installedLibraries_.insert(name);
    }
    sdkImports_ = packageSdkImports(project, receipt.at("source_libraries"));
    if (publisherBound_)
        declarations_ = readOperations(publisherOperations, project, target);
    if (!path_.empty()) {
        const auto limit = resourceBudget().indexedBytes;
        const auto bytes = tools::readFile(path_, limit);
        tools::require(tools::sha256(bytes) == digest_, "package effects SHA-256 mismatch");
        const auto document = tools::parseJson(bytes, limit);
        checkSdkImports(document, sdkImports_);
        auto reviewed = readOperations(document.at("operations"), project, target);
        tools::require(!publisherBound_ || reviewed == declarations_,
                       "consumer package operations differ from pinned publisher requirements");
        declarations_ = std::move(reviewed);
    }
    if (requireCoverage_) {
        MethodOffsets declared;
        for (const auto& declaration : declarations_)
            declared[declaration.first.source].insert(declaration.first.offset);
        checkPublicMethods(project, receipt, declared);
    }
}

PackageEffects::Declarations PackageEffects::readOperations(
    const tools::Json& operations, const tools::SourceProject& project, std::string_view target) const
{
    const auto limit = resourceBudget().indexedBytes;
    tools::require(operations.is_array(), "package effects operations must be an array");
    tools::require(!requireCoverage_ || !operations.empty(), "no package operations to qualify");
    Declarations declarations;
    for (const auto& row : operations) {
        tools::exactObject(row, {"source", "offset", "method", "descriptor_sha256", "requires"}, {}, "package operation");
        const auto source = tools::text(row.at("source"), "package source identity", 4608);
        const auto descriptor = descriptors_.find(libraryOf(source));
        tools::require(descriptor != descriptors_.end() && row.at("descriptor_sha256") == descriptor->second,
                       "package effects descriptor mismatch for " + source);
        const auto& offset = row.at("offset");
        tools::require(offset.is_number_unsigned() && offset.get<std::uint64_t>() <= limit,
                       "invalid package operation offset");
        Operation key{source, offset.get<std::size_t>(), tools::text(row.at("method"), "package method", 4096)};
        const auto& requirements = row.at("requires");
        tools::require(requirements.is_array(), "package operation requires a service array");
        Services services;
        for (const auto& value : requirements) {
            const auto service = tools::text(value, "package service", 64);
            if (!TargetCapabilities::known(service)) {
                auto message = "target " + std::string(target) + " unknown package capability " + service +
                               " declared by " + key.method;
                const auto path = importPath(project, source);
                if (path.empty())
                    message += " in unresolved source " + source;
                else
                    message += " on import path " + path;
                Diagnostic diagnostic(message, key.offset);
                diagnostic.path = source;
                throw diagnostic;
            }
            tools::require(services.insert(service).second, "duplicate package capability " + service);
        }
        tools::require(declarations.emplace(std::move(key), std::move(services)).second,
                       "duplicate package operation declaration");
    }
    return declarations;
}

void PackageEffects::entry(const ScalarFunction& function)
{
    const auto library = libraryOf(function.sourceFile);
    if (!library.empty() && !installedLibraries_.contains(library))
        boundaries_.insert(&function);
}

void PackageEffects::call(const ScalarFunction& caller, const ScalarFunction& callee)
{
    callers_[&callee].push_back(&caller);
    const auto library = libraryOf(callee.sourceFile);
    // SDK calls propagate services to the publisher without introducing
    // a publisher declaration for a method owned by the installed SDK.
    if (!library.empty() && !installedLibraries_.contains(library) && library != libraryOf(caller.sourceFile))
        boundaries_.insert(&callee);
}

void PackageEffects::demand(const ScalarFunction& function, std::string_view capability, std::size_t offset,
                            std::string_view nativeOperation)
{
    const auto [service, inserted] = services_[&function].emplace(capability);
    if (inserted)
        requirements_.push_back({&function, *service, offset, std::nullopt, nativeOperation});
}

void PackageEffects::propagate()
{
    // Seed in traversal order, then retain the first shortest path to each
    // service. Every edge points to an earlier index, even for recursion.
    for (std::size_t index = 0; index < requirements_.size(); ++index) {
        const auto requirement = requirements_[index];
        const auto edges = callers_.find(requirement.function);
        if (edges == callers_.end())
            continue;
        for (const auto* caller : edges->second) {
            if (services_[caller].emplace(requirement.service).second)
                requirements_.push_back({caller, requirement.service, requirement.useOffset, index, {}});
        }
    }
}

void PackageEffects::rejectOmission(const ScalarFunction& boundary, std::string_view service,
                                    std::string_view target, const Parents& parents,
                                    bool missingDeclaration) const
{
    std::string message = "target " + std::string(target) + " package operation " + boundary.name;
    if (missingDeclaration)
        message += " has no capability declaration for ";
    else
        message += " omits required capability ";
    message += std::string(service) + " on path " + boundaryPath(boundary, parents);

    for (const auto& requirement : requirements_) {
        if (requirement.function != &boundary || requirement.service != service)
            continue;
        const auto* use = &requirement;
        while (use->next) {
            use = &requirements_.at(*use->next);
            message += " -> " + use->function->name;
        }
        if (!use->nativeOperation.empty())
            message += " -> native operation " + std::string(use->nativeOperation);
        Diagnostic diagnostic(message, use->useOffset);
        diagnostic.path = use->function->sourceFile;
        throw diagnostic;
    }
    throw std::logic_error("missing package capability witness");
}

void PackageEffects::finish(const ScalarProgram& program, std::string_view target, const Parents& parents)
{
    if (!active())
        return;
    propagate();
    std::map<Operation, const ScalarFunction*> operations;
    for (const auto& function : program.functions) {
        if (!boundaries_.contains(&function))
            continue;
        Operation key{function.sourceFile, function.offset, function.name};
        const auto [existing, inserted] = operations.emplace(std::move(key), &function);
        if (!inserted && services_[existing->second] != services_[&function])
            rejectBoundary(function, target, parents, "has ambiguous specialized effects");
    }

    tools::Json rows = tools::Json::array();
    for (const auto& [key, function] : operations) {
        const auto& observed = services_[function];
        if (print_) {
            const auto descriptor = descriptors_.find(libraryOf(key.source));
            tools::require(descriptor != descriptors_.end(), "missing package descriptor for " + key.source);
            rows.push_back({{"source", key.source}, {"offset", key.offset}, {"method", key.method},
                            {"descriptor_sha256", descriptor->second}, {"requires", observed}});
            if (!publisherBound_)
                continue;
        }
        const auto found = declarations_.find(key);
        if (found == declarations_.end()) {
            if (!observed.empty())
                rejectOmission(*function, *observed.begin(), target, parents, true);
            rejectBoundary(*function, target, parents, "has no capability declaration");
        }
        for (const auto& service : observed) {
            if (!found->second.contains(service))
                rejectOmission(*function, service, target, parents, false);
        }
        for (const auto& service : found->second) {
            if (!observed.contains(service))
                rejectBoundary(*function, target, parents, "declares unobserved capability " + service);
        }
    }
    if (requireCoverage_) {
        for (const auto& declaration : declarations_) {
            if (!operations.contains(declaration.first))
                throw std::runtime_error("unexercised package operation " + declaration.first.method +
                    " in " + declaration.first.source);
        }
    }
    if (print_) {
        tools::Json document = {{"protocol", "pipelang.package-effects.v1"}, {"operations", std::move(rows)}};
        if (!sdkImports_.empty()) {
            document["protocol"] = "pipelang.package-effects.v2";
            document["sdk_imports"] = std::move(sdkImports_);
        }
        output_ = tools::canonical(document);
        tools::require(output_.size() <= resourceBudget().outputBytes, "package effects exceed output_bytes");
    }
}

void PackageEffects::verifyUnchanged() const
{
    if (!path_.empty())
        tools::require(tools::sha256(tools::readFile(path_, resourceBudget().indexedBytes)) == digest_,
                       "package effects changed during compilation");
}

}
