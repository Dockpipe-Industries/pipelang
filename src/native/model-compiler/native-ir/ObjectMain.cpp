// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../../support/profiling/CompilerProfile.hpp"
#include "ScalarFunction.hpp"
#include "InterruptContract.hpp"
#include "Target.hpp"
#include "ScalarImports.hpp"
#include "TargetDescription.hpp"
#include "PackageEffects.hpp"
#include "NativeStaticUnit.hpp"
#include "ApplicationLink.hpp"
#include "NativeLinkedSignatures.hpp"
#include "NativeDependencySet.hpp"
#include "../NativeDependencySignature.hpp"
#include "CInteropObject.hpp"
#include "../CInteropCompiler.hpp"
#include "CppOwner.hpp"
#include "../composition.hpp"
#include "../CompositionPlanner.hpp"
#include "../CompositionFactoryProfile.hpp"
#include "../../sdk-tools/SourceProject.hpp"
#include "../../sdk-tools/PackageTargetLock.hpp"
#include "../../sdk-tools/ResourceBudgetReceipt.hpp"
#include "../../sdk-tools/source_set.hpp"

#include <algorithm>
#include <charconv>
#include <iostream>

namespace {

using namespace pipelang;
namespace fs = std::filesystem;

// Clang's driver accepts CPU and ABI options in a different spelling
// from llc. Forward each signed LLVM feature separately to the frontend.
void appendClangMachineOptions(std::vector<std::string>& arguments, const models::native_ir::Target& target)
{
    using models::native_ir::Architecture;
    if (target.architecture == Architecture::X86) {
        const auto cpu = target.abi.cpu.empty() ? std::string_view("pentiumpro") : target.abi.cpu;
        arguments.push_back("-march=" + std::string(cpu));
    } else if (!target.abi.cpu.empty()) {
        arguments.push_back("-mcpu=" + std::string(target.abi.cpu));
    }
    if (target.architecture == Architecture::Arm32)
        arguments.push_back("-mfloat-abi=" + std::string(target.abi.floatAbi));
    if (!target.llvmAbi.empty())
        arguments.push_back("-mabi=" + std::string(target.llvmAbi));

    auto features = target.llvmFeatures;
    while (!features.empty()) {
        const auto end = features.find(',');
        arguments.insert(arguments.end(), {"-Xclang", "-target-feature", "-Xclang",
            std::string(features.substr(0, end))});
        if (end == std::string_view::npos)
            break;
        features.remove_prefix(end + 1);
    }
}

// Recheck the exact compiler artifact a downstream linker will consume.
// Object identity does not certify package effects or a final application.
void checkObjectTarget(tools::Arguments& arguments)
{
    const auto name = arguments.take("--target");
    auto target = models::native_ir::findTarget(name);
    const fs::path path = arguments.take("--object");
    const auto digest = arguments.take("--object-sha256");
    tools::exactHash(digest);
    const auto linkDigest = arguments.optional("--link-sdk-sha256");
    const auto sdkVersion = arguments.optional("--macos-sdk-version");
    if (target.environment == models::native_ir::TargetEnvironment::MacOS && !linkDigest.empty())
        target.selectMacDeployment(arguments.optional("--macos-deployment-target", "11.0"));
    const auto selection = models::native_ir::selectCapabilities(target, arguments, linkDigest, sdkVersion);
    arguments.finish();
    tools::require(!selection.description.empty(), "object target check requires a pinned target description");

    const auto bytes = tools::readFile(path, 2U << 20);
    tools::require(tools::sha256(bytes) == digest, "object SHA-256 mismatch");
    tools::require(models::native_ir::matchesObjectTarget(bytes, target),
        "relocatable object does not match target " + name + " (" + std::string(target.triple) + ")");
    if (target.environment == models::native_ir::TargetEnvironment::Freestanding)
        models::native_ir::validateFreestandingObject(bytes, target);
    selection.verifyUnchanged();
}

/// Absence selects the status-only ABI. A reply count requires exactly
/// one positive integer and an explicit borrowed parent and identifier.
models::BorrowedIdentifierAbi borrowedIdentifierAbi(tools::Arguments& arguments)
{
    models::BorrowedIdentifierAbi abi;
    abi.enabled = arguments.flag("--c-interop-borrow-identifier");
    const auto words = arguments.repeated("--c-interop-output-words");
    const auto bytes = arguments.repeated("--c-interop-output-bytes");
    if (words.empty() && bytes.empty())
        return abi;

    tools::require(abi.enabled && words.size() + bytes.size() == 1,
        "choose one reply count with --c-interop-borrow-identifier");
    const auto& count = words.empty() ? bytes.front() : words.front();
    auto& capacity = words.empty() ? abi.outputBytes : abi.outputWords;
    const auto end = count.data() + count.size();
    const auto parsed = std::from_chars(count.data(), end, capacity);
    tools::require(parsed.ec == std::errc{} && parsed.ptr == end && capacity != 0,
        "borrowed reply count requires a positive decimal integer");
    return abi;
}

const models::ModuleSource* findSource(const std::vector<models::ModuleSource>& sources,
                                      std::string_view path)
{
    const auto source = std::find_if(sources.begin(), sources.end(), [path](const auto& fragment) {
        return fragment.path == path;
    });
    return source == sources.end() ? nullptr : &*source;
}

void requirePublicSymbol(std::string_view symbol, std::string_view option)
{
    constexpr std::string_view letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_";
    constexpr std::string_view characters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789";
    tools::require(!symbol.empty() && symbol.size() <= 128 && letters.find(symbol.front()) != std::string_view::npos &&
        symbol.find_first_not_of(characters) == std::string_view::npos,
        std::string(option) + " requires a C identifier with at most 128 characters");
    tools::require(symbol != "main" && !symbol.starts_with("pipelang_native_"),
        std::string(option) + " must not use a native runtime symbol");
}

}

static int runCommand(int argc, char** argv)
{
    fs::path sourceFile;
    std::vector<models::ModuleSource> standalone;
    std::optional<tools::SourceProject> project;
    std::optional<tools::SourceSet> sourceSet;
    try {
        profiling::Span startup(profiling::Phase::Startup);
        tools::Arguments arguments(argc, argv);
        if (arguments.flag("--check-object-target")) {
            checkObjectTarget(arguments);
            return 0;
        }
        if (arguments.flag("--describe-target")) {
            std::cout << models::native_ir::describeRequestedTarget(arguments);
            return 0;
        }
        const fs::path budgetPath = arguments.optional("--resource-budget");
        const auto budgetScope = tools::selectResourceBudget(budgetPath);
        sourceFile = arguments.optional("--source");
        const fs::path modelFile = arguments.optional("--model");
        auto modelExports = arguments.repeated("--model-export");
        const fs::path projectRoot = arguments.optional("--project-root");
        const fs::path sourceSetPath = arguments.optional("--source-set");
        const fs::path sourceRoot = arguments.optional("--source-root");
        const fs::path projectEntry = arguments.optional("--project-entry");
        const fs::path sourceLibraries = arguments.optional("--source-libraries");
        const tools::SourceLibrarySdk sourceSdk{arguments.optional("--sdk-prefix"),
            arguments.optional("--sdk-manifest"), arguments.optional("--sdk-manifest-sha256")};
        const bool selectsSourceSdk = !sourceSdk.prefix.empty() || !sourceSdk.manifest.empty() ||
            !sourceSdk.manifestHash.empty();
        tools::require(!selectsSourceSdk || (!sourceLibraries.empty() && !sourceSdk.prefix.empty() &&
            !sourceSdk.manifest.empty() && !sourceSdk.manifestHash.empty()),
            "installed source libraries require --source-libraries, --sdk-prefix, --sdk-manifest and --sdk-manifest-sha256 together");
        const auto entry = arguments.take("--entry");
        const fs::path output = arguments.take("--output");
        const fs::path cInteropCxx = arguments.optional("--c-interop-cxx");
        const auto cInteropIncludes = arguments.repeated("--c-interop-include");
        const auto cInteropSymbol = arguments.optional("--c-interop-symbol");
        const auto operation = arguments.optional("--c-interop-operation");
        const auto module = arguments.optional("--c-interop-module");
        const auto borrowed = borrowedIdentifierAbi(arguments);
        tools::require(!borrowed.enabled || (operation.empty() && module.empty()),
            "borrowed identifiers require a direct entry");
        const bool hostedOwner = arguments.flag("--c-interop-hosted-owner");
        tools::require(!hostedOwner || !operation.empty(),
            "--c-interop-hosted-owner requires a checked operation");
        const auto requiredSources = arguments.repeated("--c-interop-require-source");
        tools::require(requiredSources.empty() || (!module.empty() && requiredSources.size() <= 32),
            "module preflight accepts at most 32 companion C interop sources and requires --c-interop-module");
        const bool emitInteropSource = arguments.flag("--c-interop-emit-cxx");
        const bool cInterop = emitInteropSource || borrowed.enabled || !module.empty() || !operation.empty() ||
            !cInteropCxx.empty() || !cInteropSymbol.empty() || !cInteropIncludes.empty();
        const fs::path ownerContract = arguments.optional("--cpp-owner");
        const bool owner = !ownerContract.empty();
        const fs::path clang = arguments.optional("--llvm-clang");
        const fs::path requestedLlc = (cInterop || owner || !clang.empty())
            ? arguments.optional("--llc") : arguments.take("--llc");
        const auto profile = arguments.optional("--profile", "debug");
        const auto numericEnvironments = arguments.repeated("--native-numeric-environment");
        const bool executable = arguments.flag("--executable");
        const bool processEntry = arguments.flag("--process-entry");
        const bool linuxSharedRuntime = arguments.flag("--linux-shared-runtime");
        const bool runtime = arguments.flag("--runtime") || executable;
        const bool checkedScalar = arguments.flag("--checked-scalar-v1");
        const bool sourceTrace = arguments.flag("--source-trace");
        const fs::path linkSdk = arguments.optional("--link-sdk");
        const auto linkSdkDigest = arguments.optional("--link-sdk-sha256");
        const fs::path dependencyManifest = arguments.optional("--native-dependencies");
        const auto dependencyDigest = arguments.optional("--native-dependencies-sha256");
        const fs::path linker = arguments.optional("--linker");
        const fs::path symbols = arguments.optional("--pdb");
        models::native_ir::MacApplicationTools mac{
            arguments.optional("--macos-sysroot"), arguments.optional("--macos-sdk-version"),
            arguments.optional("--dsymutil"), arguments.optional("--macos-deployment-target")};
        const auto hostSymbol = arguments.optional("--host-symbol");
        const auto numericSymbols = arguments.repeated("--numeric-symbol");
        const auto hostConstructor = arguments.optional("--host-constructor");
        const auto hostComposition = arguments.optional("--host-composition");
        const bool exposeSnapshot = arguments.flag("--host-snapshot");
        const bool allowMultipleTasks = arguments.flag("--host-multiple-tasks");
        const bool exposeObjectReferences = arguments.flag("--host-object-references");
        const auto hostMethods = arguments.repeated("--host-method");
        const auto units = arguments.repeated("--static-unit");
        const auto boundedUnit = arguments.optional("--bounded-module-unit");
        const auto part = arguments.repeated("--module-part");
        tools::require(part.empty() || !boundedUnit.empty(), "--module-part requires --bounded-module-unit");
        const auto ordinaryUnit = arguments.optional("--module-unit");
        tools::require(ordinaryUnit.empty() || boundedUnit.empty(), "choose only one module unit");
        const auto& moduleUnit = boundedUnit.empty() ? ordinaryUnit : boundedUnit;
        tools::require((units.empty() && moduleUnit.empty()) || (units.size() <= 16 && !projectRoot.empty() && !cInterop &&
                       (owner || runtime || !hostSymbol.empty()) && numericSymbols.empty() &&
                       numericEnvironments.empty() && hostComposition.empty()),
                       "--module-unit or --static-unit requires a native runtime project or its owner contract");
        const auto requestedTarget = arguments.optional("--target", "host");
        const auto* deployment = models::native_ir::linuxDeployment(requestedTarget);
        tools::require(!deployment || executable, "embedded Linux deployment requires --executable");
        const auto selectedName = requestedTarget == "host"
            ? std::string(models::native_ir::hostTargetName()) : requestedTarget;
        const auto targetName = deployment ? std::string(deployment->backend) : selectedName;
        auto target = models::native_ir::findTarget(targetName);
        const auto interruptLimits = arguments.repeated("--interrupt-max-depth");
        tools::require(!checkedScalar || (!runtime && !owner && !cInterop && hostSymbol.empty() &&
            numericSymbols.empty() && interruptLimits.empty() && dependencyManifest.empty() && !sourceTrace),
            "--checked-scalar-v1 requires a scalar object without runtime, interrupts or native services");
        std::size_t interruptDepth = 0;
        if (!interruptLimits.empty()) {
            tools::require(interruptLimits.size() == 1, "duplicate --interrupt-max-depth");
            const auto& limit = interruptLimits.front();
            const auto end = limit.data() + limit.size();
            const auto parsed = std::from_chars(limit.data(), end, interruptDepth);
            tools::require(parsed.ec == std::errc{} && parsed.ptr == end &&
                interruptDepth > 0 && interruptDepth <= 64, "--interrupt-max-depth requires 1 through 64");
            tools::require(target.environment == models::native_ir::TargetEnvironment::Freestanding &&
                !runtime && !owner && !cInterop && hostSymbol.empty() && numericSymbols.empty() &&
                dependencyManifest.empty() && !sourceTrace,
                "--interrupt-max-depth requires a freestanding scalar object without runtime or native services");
        }
        if (executable && target.environment == models::native_ir::TargetEnvironment::MacOS) {
            if (mac.deploymentTarget.empty())
                mac.deploymentTarget = "11.0";
            target.selectMacDeployment(mac.deploymentTarget);
        }
        const auto selection = models::native_ir::selectCapabilities(target, arguments, linkSdkDigest, mac.sdkVersion,
                                                                      deployment, !owner && !cInterop);
        tools::PackageTargetLock packageLock(arguments, projectRoot, selection.descriptionDigest, dependencyDigest);
        models::native_ir::PackageEffects effects(arguments, !projectRoot.empty() && !owner && !cInterop, packageLock.printing());
        const auto protectTargetInputs = [&] {
            packageLock.checkOutput(output, selection.description);
            packageLock.checkOutput(symbols, selection.description);
            effects.checkOutput(output);
            effects.checkOutput(symbols);
        };
        protectTargetInputs();
        arguments.finish();
        startup.finish();

        tools::require(clang.empty() || (clang.is_absolute() && requestedLlc.empty() && executable &&
            !owner && !cInterop), "--llvm-clang requires an absolute executable path and replaces --llc for applications");
        tools::require(!processEntry || executable, "--process-entry requires an executable");

        if (owner) {
            tools::require(!projectRoot.empty() && !cInterop && requestedLlc.empty() && !runtime && !sourceTrace &&
                hostSymbol.empty() && numericSymbols.empty() && numericEnvironments.empty() &&
                modelExports.empty() && requestedTarget == "host" &&
                (output.extension() == ".cpp" || output.extension() == ".hpp"),
                "--cpp-owner requires a project and a separate .cpp or .hpp output");
            tools::require(fs::weakly_canonical(ownerContract) != fs::weakly_canonical(output),
                "native owner output cannot overwrite the contract");
        }
        if (!budgetPath.empty()) {
            const auto profilePath = fs::weakly_canonical(budgetPath);
            tools::require(fs::weakly_canonical(fs::absolute(output)) != profilePath,
                "native output cannot overwrite the resource budget profile");
        }

        const auto inputCount = static_cast<int>(!sourceFile.empty()) +
            static_cast<int>(!projectRoot.empty()) + static_cast<int>(!sourceSetPath.empty()) +
            static_cast<int>(!modelFile.empty());
        tools::require(inputCount == 1, "select exactly one --source, --model, --project-root or --source-set");
        if (!modelFile.empty())
            sourceFile = modelFile;
        if (projectRoot.empty()) {
            tools::require(sourceRoot.empty() && projectEntry.empty() && sourceLibraries.empty(),
                "--source-root, --project-entry and --source-libraries require --project-root");
        } else {
            tools::require(!projectEntry.empty(), "--project-root requires --project-entry");
        }
        tools::require(!linuxSharedRuntime || executable, "--linux-shared-runtime requires --executable");
        const bool hostedDependencies = !hostSymbol.empty() && !dependencyManifest.empty() && !runtime;
        if (hostedDependencies && target.environment == models::native_ir::TargetEnvironment::MacOS)
            target.selectMacDeployment("11.0");
        std::optional<models::native_ir::NativeDependencySet> dependencies;
        if (!dependencyManifest.empty() || !dependencyDigest.empty()) {
            tools::require((executable || hostedDependencies) && !dependencyManifest.empty() && !dependencyDigest.empty(),
                "--native-dependencies and --native-dependencies-sha256 require each other and --executable or --host-symbol");
            dependencies.emplace(target, dependencyManifest, dependencyDigest);
        }
        std::optional<models::native_ir::ApplicationLink> applicationLink;
        if (executable) {
            applicationLink.emplace(target, linkSdk, linkSdkDigest, linker, output, symbols, std::move(mac), budgetPath,
                                    linuxSharedRuntime, deployment);
        } else {
            tools::require(linkSdk.empty() && linkSdkDigest.empty() && (linker.empty() || hostedDependencies) && symbols.empty(),
                "--link-sdk, --link-sdk-sha256, --linker and --pdb require --executable");
            tools::require(mac.sysroot.empty() && mac.sdkVersion.empty() && mac.dsymutil.empty() &&
                mac.deploymentTarget.empty(), "macOS tool arguments require --executable");
            tools::require(emitInteropSource || owner || output.extension() == target.extension,
                "native object output for " + targetName + " must use " + std::string(target.extension));
        }
        tools::require(profile == "debug" || profile == "release", "native profile must be debug or release");
        if (cInterop) {
            if (emitInteropSource) {
                tools::require(output.extension() == ".cpp" && cInteropCxx.empty() && cInteropIncludes.empty() &&
                    operation.empty() && module.empty() && !borrowed.enabled && !owner,
                    "C interop source emission requires a direct entry and .cpp output without compiler options");
            } else {
                tools::require(cInteropCxx.is_absolute() && !cInteropSymbol.empty(),
                    "C interop requires an absolute --c-interop-cxx and --c-interop-symbol");
            }
            requirePublicSymbol(cInteropSymbol, "--c-interop-symbol");
            if (!operation.empty())
                tools::require(models::validNativeOperation(operation), "invalid native dependency operation");
            tools::require(targetName == models::native_ir::hostTargetName(),
                "C interop requires the native host target");
            tools::require(!sourceFile.empty() && sourceFile.extension() == ".pipe" && modelFile.empty() &&
                modelExports.empty() && !runtime && !sourceTrace && requestedLlc.empty() &&
                numericSymbols.empty() && numericEnvironments.empty() && hostSymbol.empty() &&
                hostConstructor.empty() && hostComposition.empty() && hostMethods.empty() &&
                !exposeSnapshot && !allowMultipleTasks && !exposeObjectReferences,
                "C interop requires a standalone source and a host relocatable object");
            tools::require(fs::weakly_canonical(sourceFile) != fs::weakly_canonical(output),
                "C interop output cannot overwrite the source");
            auto& fragment = standalone.emplace_back();
            fragment.path = sourceFile.filename().string();
            fragment.source = tools::readFile(sourceFile, 64U << 10);
            std::string object;
            if (emitInteropSource) {
                object = models::generateCInterop(models::parseCInterop(fragment.source), entry,
                    cInteropSymbol, {}, {}, {}, false, {});
            } else {
                object = models::native_ir::compileCInteropObject(fragment.source, entry,
                    cInteropSymbol, cInteropCxx, output, profile == "debug", cInteropIncludes,
                    operation, module, requiredSources, hostedOwner, borrowed);
            }
            tools::require(tools::readFile(sourceFile, 64U << 10) == fragment.source,
                "native source changed during compilation");
            tools::verifyResourceBudgetUnchanged();
            tools::atomicWrite(fs::absolute(output), object);
            return 0;
        }
        tools::require(numericSymbols.size() <= 1, "duplicate argument --numeric-symbol");
        const bool numeric = !numericSymbols.empty();
        tools::require(numericEnvironments.size() <= 1, "duplicate argument --native-numeric-environment");
        const bool activeHostFloating = !numericEnvironments.empty();
        tools::require(!activeHostFloating || numericEnvironments.front() == "active-host",
            "native numeric environment must be active-host when specified");
        tools::require(!activeHostFloating || runtime || !hostSymbol.empty() || numeric,
            "active-host floating point requires a native runtime or hosted object or numeric export");
        tools::require(!numeric || (activeHostFloating && !runtime && hostSymbol.empty()),
            "--numeric-symbol requires a separate active-host numeric object");
        tools::require(owner || !clang.empty() || requestedLlc.is_absolute(), "--llc must be an absolute LLVM executable path");
        tools::require(modelFile.empty() || !hostSymbol.empty(), "--model requires --host-symbol");
        tools::require(modelExports.empty() || !modelFile.empty(), "--model-export requires --model");
        const bool explicitObjectModel = !modelExports.empty();
        tools::require(modelFile.empty() || hostComposition.empty(), "native hosted composition requires project source");
        tools::require(!runtime || hostSymbol.empty(), "select either --runtime or --host-symbol");
        tools::require(!sourceTrace || runtime, "--source-trace requires the native runtime");
        tools::require(hostMethods.empty() || !hostSymbol.empty(), "--host-method requires --host-symbol");
        tools::require(hostConstructor.empty() || !hostSymbol.empty(), "--host-constructor requires --host-symbol");
        tools::require(hostConstructor.empty() ||
            (hostConstructor.size() <= 1024 && hostConstructor.front() == '(' && hostConstructor.back() == ')'),
            "--host-constructor requires a parenthesized parameter type list, such as (int)");
        tools::require(!exposeSnapshot || !hostSymbol.empty(), "--host-snapshot requires --host-symbol");
        tools::require(!allowMultipleTasks || !hostSymbol.empty(), "--host-multiple-tasks requires --host-symbol");
        tools::require(!exposeObjectReferences || !hostSymbol.empty(), "--host-object-references requires --host-symbol");
        tools::require(hostComposition.empty() || (!hostSymbol.empty() && exposeObjectReferences),
            "--host-composition requires --host-symbol and --host-object-references");
        if (!hostSymbol.empty())
            requirePublicSymbol(hostSymbol, "--host-symbol");
        if (numeric)
            requirePublicSymbol(numericSymbols.front(), "--numeric-symbol");
        const auto requireRuntime = [&] {
            tools::require(!target.runtimeTriple.empty(),
                "the native application runtime is unavailable for " + targetName);
        };
        // A runtime package can be checked for forbidden services even on a
        // scalar-only target. Keep other unsupported modes fail-fast.
        const bool checkPackageFirst = runtime && !sourceLibraries.empty();
        if (!checkPackageFirst && (runtime || !hostSymbol.empty() || numeric))
            requireRuntime();

        if (!sourceSetPath.empty()) {
            tools::require(hostComposition.empty(), "native hosted composition requires project source");
            sourceSet.emplace(tools::SourceSet::load(sourceSetPath));
            standalone = sourceSet->sourceModules();
        } else if (projectRoot.empty()) {
            tools::require(sourceFile.extension() == ".pipe", "native input must be a .pipe file");
            auto& fragment = standalone.emplace_back();
            fragment.path = sourceFile.filename().string();
            fragment.source = tools::readFile(sourceFile, 64U << 10);
            auto header = models::parseModuleHeader(fragment.source);
            fragment.name = header.module.empty()
                ? models::moduleIdentityFromStem(sourceFile.stem().string()) : std::move(header.module);
        } else {
            project = tools::SourceProject::load(projectRoot, sourceRoot.empty() ? fs::path("src") : sourceRoot,
                                                 projectEntry, sourceLibraries, sourceSdk);
        }

        if (project) {
            std::string objectMode = "scalar";
            if (checkedScalar)
                objectMode = "checked-scalar-v1";
            else if (runtime)
                objectMode = "runtime";
            else if (!hostSymbol.empty())
                objectMode = "hosted";
            else if (numeric)
                objectMode = "numeric";

            const tools::PackageEntryContract contract{
                .entry = entry,
                .mode = objectMode,
                .symbol = numeric ? numericSymbols.front() : hostSymbol,
                .methods = hostMethods,
                .modelExports = modelExports,
                .constructor = hostConstructor,
                .composition = hostComposition,
                .snapshot = exposeSnapshot,
                .multipleTasks = allowMultipleTasks,
                .objectReferences = exposeObjectReferences,
                .activeHostFloating = activeHostFloating,
                .processEntry = processEntry
            };

            packageLock.admit(*project, sourceLibraries, effects.digest(), effects.printing(),
                              effects.requiresCoverage(), contract, sourceSdk, linker);
            protectTargetInputs();
            effects.admit(*project, packageLock.publisherOperations(), selectedName);
        }
        const auto& sources = project ? project->modules() : standalone;
        const auto checked = [&] {
            if (sourceSet) {
                auto exports = sourceSet->exportedModels();
                const bool objectModel = !exports.empty();
                auto program = models::linkModules(sources, sourceSet->entryModule(), objectModel);
                program.activeHostNumericEnvironment = numeric;
                return models::CheckedProgram::complete(std::move(program), objectModel, std::move(exports));
            }
            if (!modelFile.empty()) {
                const auto& fragment = standalone.front();
                auto program = models::parse(fragment.source, explicitObjectModel);
                if (!program.module.empty() || !program.imports.empty()) {
                    const auto* message = explicitObjectModel ? "v3 module/import declarations require a closed modules request"
                                                      : "module and import declarations require pipelang.native-model.v2";
                    throw models::Diagnostic(message, 0);
                }
                for (auto& declaration : program.declarations) {
                    declaration.sourceName = declaration.name;
                    declaration.originPath = fragment.path;
                }
                program.activeHostNumericEnvironment = numeric;
                return models::CheckedProgram::complete(std::move(program), explicitObjectModel, std::move(modelExports));
            }
            const auto& module = project ? project->entryModule() : standalone.front().name;
            if (!units.empty() || !moduleUnit.empty())
                return models::native_ir::NativeStaticUnit::project(sources, module, units, entry, moduleUnit,
                                                                    !boundedUnit.empty(), part);
            return models::CheckedProgram::project(sources, module, numeric, true);
        }();
        if (owner) {
            const auto contract = tools::readFile(ownerContract, 64U << 10);
            const auto descriptor = tools::parseJson(contract);
            const bool snapshot = descriptor.value("protocol", "") == "pipelang.cpp-snapshot.v1";
            const bool inlineScalar = descriptor.value("protocol", "") == "pipelang.cpp-scalar-method.v1" &&
                descriptor.value("inline", false);
            tools::require(output.extension() == (snapshot || inlineScalar ? ".hpp" : ".cpp"),
                "snapshot readers require .hpp output, inline scalar methods require .hpp output "
                "and other owner implementations require .cpp output");
            const auto generated = models::native_ir::emitCppOwner(checked, entry, descriptor);
            tools::require(tools::readFile(ownerContract, 64U << 10) == contract,
                "native owner contract changed during compilation");
            project->verifyUnchanged();
            tools::verifyResourceBudgetUnchanged();
            tools::atomicWrite(fs::absolute(output), generated);
            return 0;
        }
        const auto& program = checked.definition();
        const auto compositions = program.compositions.empty() ? std::vector<models::CompositionGraph>{}
            : models::planCompositions(program);
        const models::CompositionGraph* composition = nullptr;
        if (!hostComposition.empty()) {
            const auto found = std::find_if(compositions.begin(), compositions.end(), [&](const auto& candidate) {
                return candidate.name == hostComposition;
            });
            tools::require(found != compositions.end(), "native hosted composition was not found");
            composition = &*found;
            const std::vector<models::CompositionGraph> selected{*composition};
            models::CompositionFactoryProfile(program, selected).admit();
        }

        const auto verifySourceSetOutputs = [&] {
            if (!sourceSet)
                return;

            const auto& inputs = sourceSet->dependencies();
            const auto isInput = [&](const fs::path& destination) {
                if (destination.empty())
                    return false;
                return std::ranges::find(inputs, fs::weakly_canonical(fs::absolute(destination))) != inputs.end();
            };
            tools::require(!isInput(output) && !isInput(symbols),
                "native output cannot overwrite a source-set input");
        };
        verifySourceSetOutputs();

        const auto lowered = [&] {
            const profiling::Span phase(profiling::Phase::Lowering);
            if (numeric)
                return models::native_ir::lowerNumericProgram(checked, entry, numericSymbols.front());
            if (!hostSymbol.empty())
                return models::native_ir::lowerHostedProgram(checked, entry, hostSymbol, hostMethods, {
                    .exposesSnapshot = exposeSnapshot, .allowsMultipleTasks = allowMultipleTasks,
                    .exposesObjectReferences = exposeObjectReferences, .constructorSignature = hostConstructor,
                    .composition = composition, .activeHostFloating = activeHostFloating,
                    .requiresExportedModel = explicitObjectModel
                });
            if (runtime)
                return models::native_ir::lowerRuntimeProgram(checked, entry, processEntry);
            return models::native_ir::lowerScalarProgram(checked, entry, checkedScalar);
        }();
        if (interruptDepth)
            models::native_ir::checkInterruptContract(lowered, target.name, interruptDepth);
        selection.capabilities.check(lowered, effects, dependencies ? &*dependencies : nullptr);
        if (checkPackageFirst)
            requireRuntime();
        const auto operations = models::native_ir::nativeOperations(lowered);
        if (!operations.empty()) {
            tools::require(dependencies.has_value(),
                "missing installed native operation: " + *operations.begin() + " (no pinned dependency manifest)");
            dependencies->requireOperations(operations);
            using models::native_ir::OperationFilter;
            const auto nonblocking = models::native_ir::nativeOperations(lowered, OperationFilter::Nonblocking);
            dependencies->requireCleanup(models::native_ir::nativeOperations(lowered, OperationFilter::Cleanup));
            if (hostedDependencies) {
                tools::require(!allowMultipleTasks, "hosted native operations require exclusive receiver access");
                // A call with a continuation runs on a worker. Its ticket
                // cannot enter the receiver's owner-thread registry.
                for (const auto& function : lowered.functions) {
                    for (const auto& block : function.blocks) {
                        for (const auto& instruction : block.instructions) {
                            const auto* call = std::get_if<models::native_ir::NativeDependencyCall>(&instruction.operation);
                            tools::require(!call || call->result.has_value(),
                                "hosted native operations require synchronous Native.Call");
                        }
                    }
                }
            }
            dependencies->requireNonblocking(nonblocking);
        }
        const auto verifySources = [&] {
            protectTargetInputs();
            selection.verifyUnchanged();
            effects.verifyUnchanged();
            tools::verifyResourceBudgetUnchanged();
            if (project) {
                project->verifyUnchanged();
                packageLock.verifyUnchanged();
            } else if (sourceSet) {
                sourceSet->verifyUnchanged();
                verifySourceSetOutputs();
            } else {
                tools::require(tools::readFile(sourceFile, 64U << 10) == standalone.front().source,
                    "native source changed during compilation");
            }
        };
        // Discovery describes a proposed policy. It cannot produce a
        // checked package object until the caller pins those declarations.
        if (checkedScalar && effects.printing()) {
            verifySources();
            std::cout << effects.output();
            return 0;
        }
        const bool debug = profile == "debug";
        const auto llvmIr = models::native_ir::emitLlvmIr(lowered, sources, target, debug, sourceTrace, activeHostFloating);
        std::vector<std::string> codeGenerator;
        if (clang.empty()) {
            codeGenerator = {tools::nativeExecutable(requestedLlc).string(), debug ? "-O0" : "-O2",
                "-filetype=obj", "-o", "-"};
            // Preserve the i686 baseline without assuming MMX or SSE support.
            if (target.architecture == models::native_ir::Architecture::X86 && target.abi.cpu.empty())
                codeGenerator.push_back("-mcpu=pentiumpro");
            if (!target.abi.cpu.empty())
                codeGenerator.push_back("-mcpu=" + std::string(target.abi.cpu));
            if (target.architecture == models::native_ir::Architecture::Arm32)
                codeGenerator.push_back("-float-abi=" + std::string(target.abi.floatAbi));
            if (!target.llvmFeatures.empty())
                codeGenerator.push_back("-mattr=" + std::string(target.llvmFeatures));
            if (!target.llvmAbi.empty())
                codeGenerator.push_back("-target-abi=" + std::string(target.llvmAbi));
        } else {
            // LLVM-MinGW and Xcode ship Clang without a separate llc. Compile
            // only the checked IR. ApplicationLink still owns the final link.
            codeGenerator = {tools::nativeExecutable(clang).string(), "-target", std::string(target.runtimeTriple),
                "-x", "ir", "-c", debug ? "-O0" : "-O2", "-", "-o", "-"};
            appendClangMachineOptions(codeGenerator, target);
        }
        if (((!hostSymbol.empty() || numeric) && target.format == models::native_ir::ObjectFormat::Elf) ||
            target.environment == models::native_ir::TargetEnvironment::Android)
            codeGenerator.push_back("-relocation-model=pic");
        // AVR fast allocation spills live checked arithmetic values across blocks.
        // Allocate registers across the function while retaining -O0 and DWARF.
        if (checkedScalar && debug && target.architecture == models::native_ir::Architecture::Avr) {
            if (!clang.empty())
                codeGenerator.push_back("-mllvm");
            codeGenerator.push_back("-optimize-regalloc");
        }
        // GlobalISel drops the locations of async frame slots on AArch64
        // at -O0. Keep debug builds unoptimized and preserve the DWARF
        // locations of both the resumed parameter and its locals.
        if (runtime && debug && (targetName == "linux-arm64" || targetName == "macos-arm64")) {
            if (!clang.empty())
                codeGenerator.push_back("-mllvm");
            codeGenerator.push_back("-global-isel=false");
        }
        // FastISel materializes packed receiver slot addresses and spills
        // them across blocks at -O0. Select via SelectionDAG so ordinary
        // stack addressing folds without optimizing away debug variables.
        if (debug && !hostSymbol.empty() && targetName == "linux-x64") {
            codeGenerator.push_back("-fast-isel=false");
            // Keep -O0 and the source-level frame intact. Allocate machine
            // registers across blocks so polling does not spill every live
            // value on each edge of the receiver's control flow.
            codeGenerator.push_back("-optimize-regalloc");
        }
        // A stable frame base lets i686 describe unwinding without a new
        // call frame adjustment for every pushed argument in large programs.
        if (runtime && !debug && !sourceTrace && targetName == "linux-i686-sse2-hosted") {
            if (clang.empty())
                codeGenerator.push_back("-frame-pointer=all");
            else
                codeGenerator.push_back("-fno-omit-frame-pointer");
        }
        // RV64 emits paired relocations for line-table transitions. Retain source
        // locations but avoid extra line-zero rows for generated release blocks.
        if (runtime && !debug && !sourceTrace && targetName == "linux-rv64gc-hosted") {
            if (!clang.empty())
                codeGenerator.push_back("-mllvm");
            codeGenerator.push_back("-use-unknown-locations=Disable");
        }
        const auto object = profiling::measure(profiling::Phase::ObjectEmission, [&] {
            return tools::process(codeGenerator, llvmIr, std::chrono::seconds(30), 2U << 20);
        });

        tools::require(object.exit == 0, "LLVM object emission failed for " + targetName + ": " + object.diagnostic);
        tools::require(object.diagnostic.empty(), "LLVM reported an object emission diagnostic: " + object.diagnostic);
        if (!models::native_ir::matchesObjectTarget(object.output, target)) {
            auto message = "LLVM did not produce a relocatable object for " + targetName;
            if (target.environment == models::native_ir::TargetEnvironment::FreeBSD ||
                (target.architecture == models::native_ir::Architecture::X86 &&
                 target.environment == models::native_ir::TargetEnvironment::Freestanding))
                message += ". Expected ELF object tagged " + std::string(target.triple);
            if (target.environment == models::native_ir::TargetEnvironment::Android)
                message += ". Expected an Android ELF object tagged " + std::string(target.triple);
            if (target.environment == models::native_ir::TargetEnvironment::IOS ||
                target.environment == models::native_ir::TargetEnvironment::IOSSimulator)
                message += ". Expected LC_BUILD_VERSION for " + std::string(target.triple);
            if (target.format == models::native_ir::ObjectFormat::Wasm)
                message += ". Expected a tagged wasm32 scalar object without host imports";
            if (target.architecture == models::native_ir::Architecture::Avr)
                message += ". Expected ELF32 for " + std::string(target.abi.cpu) +
                    " with " + std::string(target.abi.isa) + " architecture flags";
            if (target.architecture == models::native_ir::Architecture::Arm32) {
                if (target.environment == models::native_ir::TargetEnvironment::Freestanding)
                    message += ". Expected ELF32 EABI5 Thumb for " + std::string(target.abi.cpu) +
                        " with " + std::string(target.abi.floatAbi) + " float ABI";
                else
                    message += ". Expected ELF32 EABI5 Cortex-A7 with VFPv4, 8-byte alignment and AAPCS VFP arguments";
            }
            if (!target.riscvArch.empty())
                message += ". Expected ELF" + std::to_string(target.pointerBits()) + ", ABI " +
                           std::string(target.llvmAbi) + ", 16-byte stack alignment and ISA " +
                           std::string(target.riscvArch);
            if (!target.abi.soc.empty())
                message += ", chip marker " + std::string(target.abi.soc);
            throw std::runtime_error(message);
        }
        if (target.environment == models::native_ir::TargetEnvironment::Freestanding)
            models::native_ir::validateFreestandingObject(object.output, target);
        else if (numeric && !sourceLibraries.empty())
            models::native_ir::verifyNumericPackageImports(target, object.output, numericSymbols.front());
        else if (!runtime && !numeric && hostSymbol.empty() && !sourceLibraries.empty() && operations.empty())
            models::native_ir::ScalarImports::validate(object.output, target);
        std::set<std::string> runtimeImports;
        if ((runtime || !hostSymbol.empty()) && !sourceLibraries.empty() &&
            target.format != models::native_ir::ObjectFormat::Wasm)
            runtimeImports = models::native_ir::verifyPackageImports(
                target.format, object.output, llvmIr, operations, selectedName, hostSymbol);

        if (applicationLink || hostedDependencies)
            packageLock.verifyLinker();
        if (applicationLink) {
            applicationLink->publish(object.output, verifySources, dependencies ? &*dependencies : nullptr,
                                     operations, runtimeImports);
        } else if (hostedDependencies) {
            models::native_ir::publishHostedDependencies(target, linker, output, object.output, hostSymbol,
                verifySources, *dependencies, operations);
        } else {
            verifySources();
            tools::atomicWrite(fs::absolute(output), object.output);
        }
        std::cout << packageLock.output() << effects.output();
        return 0;
    } catch (const models::Diagnostic& error) {
        const auto& sources = project ? project->modules() : standalone;
        const auto* fragment = findSource(sources, error.path);
        if (!fragment && !sourceFile.empty() && !standalone.empty())
            fragment = &standalone.front();
        if (fragment) {
            std::cerr << (sourceFile.empty() ? fragment->path : sourceFile.string()) << ':'
                      << models::native_ir::sourceLine(fragment->source, error.offset) << ": ";
        } else {
            std::cerr << "pipelang-objectc: ";
        }
        std::cerr << error.what() << '\n';
    } catch (const std::exception& error) {
        std::cerr << "pipelang-objectc: " << error.what() << '\n';
    }

    return 1;
}

int main(int argc, char** argv)
{
    return pipelang::profiling::run("pipelang-objectc", runCommand, argc, argv);
}
