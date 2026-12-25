// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../../support/profiling/CompilerProfile.hpp"
#include "ScalarFunction.hpp"
#include "Target.hpp"
#include "NativeStaticUnit.hpp"
#include "ApplicationLink.hpp"
#include "NativeDependencySet.hpp"
#include "../NativeDependencySignature.hpp"
#include "CInteropObject.hpp"
#include "../CInteropCompiler.hpp"
#include "CppOwner.hpp"
#include "../composition.hpp"
#include "../CompositionPlanner.hpp"
#include "../CompositionFactoryProfile.hpp"
#include "../../sdk-tools/SourceProject.hpp"
#include "../../sdk-tools/ResourceBudgetReceipt.hpp"
#include "../../sdk-tools/source_set.hpp"

#include <algorithm>
#include <charconv>
#include <iostream>

namespace {

using namespace pipelang;
namespace fs = std::filesystem;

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
        const auto targetName = requestedTarget == "host"
            ? std::string(models::native_ir::hostTargetName()) : requestedTarget;
        const auto& target = models::native_ir::findTarget(targetName);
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
        std::optional<models::native_ir::NativeDependencySet> dependencies;
        if (!dependencyManifest.empty() || !dependencyDigest.empty()) {
            tools::require((executable || hostedDependencies) && !dependencyManifest.empty() && !dependencyDigest.empty(),
                "--native-dependencies and --native-dependencies-sha256 require each other and --executable or --host-symbol");
            dependencies.emplace(target, dependencyManifest, dependencyDigest);
        }
        std::optional<models::native_ir::ApplicationLink> applicationLink;
        if (executable) {
            applicationLink.emplace(target, linkSdk, linkSdkDigest, linker, output, symbols, std::move(mac), budgetPath,
                                    linuxSharedRuntime);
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
        tools::require((!runtime && hostSymbol.empty()) || !target.runtimeTriple.empty(),
            "the native application runtime is unavailable for " + targetName);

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
            return models::native_ir::lowerScalarProgram(checked, entry);
        }();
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
        const bool debug = profile == "debug";
        const auto llvmIr = models::native_ir::emitLlvmIr(lowered, sources, target, debug, sourceTrace, activeHostFloating);
        std::vector<std::string> codeGenerator;
        if (clang.empty()) {
            codeGenerator = {tools::nativeExecutable(requestedLlc).string(), debug ? "-O0" : "-O2",
                "-filetype=obj", "-o", "-"};
        } else {
            // LLVM-MinGW and Xcode ship Clang without a separate llc. Compile
            // only the checked IR. ApplicationLink still owns the final link.
            codeGenerator = {tools::nativeExecutable(clang).string(), "-target", std::string(target.runtimeTriple),
                "-x", "ir", "-c", debug ? "-O0" : "-O2", "-", "-o", "-"};
        }
        if ((!hostSymbol.empty() || numeric) && target.format == models::native_ir::ObjectFormat::Elf)
            codeGenerator.push_back("-relocation-model=pic");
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
        const auto object = profiling::measure(profiling::Phase::ObjectEmission, [&] {
            return tools::process(codeGenerator, llvmIr, std::chrono::seconds(30), 2U << 20);
        });

        tools::require(object.exit == 0, "LLVM object emission failed for " + targetName + ": " + object.diagnostic);
        tools::require(object.diagnostic.empty(), "LLVM reported an object emission diagnostic: " + object.diagnostic);
        tools::require(models::native_ir::matchesObjectTarget(object.output, target),
            "LLVM did not produce a relocatable object for " + targetName);
        const auto verifySources = [&] {
            tools::verifyResourceBudgetUnchanged();
            if (project) {
                project->verifyUnchanged();
            } else if (sourceSet) {
                sourceSet->verifyUnchanged();
                verifySourceSetOutputs();
            } else {
                tools::require(tools::readFile(sourceFile, 64U << 10) == standalone.front().source,
                    "native source changed during compilation");
            }
        };
        if (applicationLink) {
            applicationLink->publish(object.output, verifySources, dependencies ? &*dependencies : nullptr, operations);
        } else if (hostedDependencies) {
            models::native_ir::publishHostedDependencies(target, linker, output, object.output,
                verifySources, *dependencies, operations);
        } else {
            verifySources();
            tools::atomicWrite(output, object.output);
        }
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
