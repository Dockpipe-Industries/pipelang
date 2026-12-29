// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TargetCapabilities.hpp"
#include "LinuxDeployment.hpp"
#include "../../sdk-tools/manifest.hpp"

namespace pipelang::models::native_ir {

inline std::string_view environmentName(TargetEnvironment environment)
{
    switch (environment) {
    case TargetEnvironment::Linux: return "linux-gnu";
    case TargetEnvironment::FreeBSD: return "freebsd";
    case TargetEnvironment::Windows: return "windows-ucrt";
    case TargetEnvironment::MacOS: return "macos";
    case TargetEnvironment::Freestanding: return "freestanding";
    case TargetEnvironment::Browser: return "browser";
    case TargetEnvironment::WasiPreview1: return "wasi-preview1";
    case TargetEnvironment::Restricted: return "restricted";
    case TargetEnvironment::Android: return "android";
    case TargetEnvironment::IOS: return "ios";
    case TargetEnvironment::IOSSimulator: return "ios-simulator";
    }
    throw std::invalid_argument("unknown target environment");
}

inline std::string_view architectureName(Architecture architecture)
{
    switch (architecture) {
    case Architecture::X64: return "x86-64";
    case Architecture::X86: return "x86";
    case Architecture::Arm32: return "arm";
    case Architecture::Avr: return "avr";
    case Architecture::Xtensa: return "xtensa";
    case Architecture::Wasm32: return "wasm32";
    case Architecture::Arm64: return "arm64";
    case Architecture::RiscV32: return "riscv32";
    case Architecture::RiscV64: return "riscv64";
    }
    throw std::invalid_argument("unknown target architecture");
}

inline std::string_view formatName(ObjectFormat format)
{
    switch (format) {
    case ObjectFormat::Elf: return "elf";
    case ObjectFormat::Coff: return "coff";
    case ObjectFormat::MachO: return "mach-o";
    case ObjectFormat::Wasm: return "wasm";
    }
    throw std::invalid_argument("unknown target object format");
}

// Descriptions are generated from admitted targets. A consumer may narrow
// services but cannot supply its own LLVM triple, ABI or deployment rules.
inline std::string describeTarget(const Target& target, const TargetCapabilities& capabilities,
                                  const std::string& linkDigest, const std::string& sdkVersion,
                                  const LinuxDeployment* deployment)
{
    tools::Json sysroot = nullptr;
    if (!linkDigest.empty()) {
        tools::exactHash(linkDigest);
        tools::require(!target.runtimeTriple.empty(), "scalar-only target has no application link SDK");
        sysroot = {{"link_sdk_sha256", linkDigest}};
    }

    tools::Json floor = nullptr;
    if (target.macDeploymentVersion) {
        const auto version = *target.macDeploymentVersion;
        floor = std::to_string(version >> 16) + "." + std::to_string((version >> 8) & 255) +
            "." + std::to_string(version & 255);
        validateMacSdkVersion(sdkVersion);
        sysroot["macos_sdk_version"] = sdkVersion;
    } else {
        tools::require(sdkVersion.empty(), "--macos-sdk-version requires a macOS application description");
    }

    if (target.environment == TargetEnvironment::Android)
        floor = "26";
    if (target.environment == TargetEnvironment::FreeBSD)
        floor = "14.0";
    if (target.environment == TargetEnvironment::IOS || target.environment == TargetEnvironment::IOSSimulator)
        floor = "16.0.0";

    tools::Json description = {
        {"protocol", "pipelang.target.v1"},
        {"id", target.name},
        {"machine", {
            {"architecture", architectureName(target.architecture)},
            {"isa", target.abi.isa},
            {"abi", target.abi.callingConvention},
            {"float_abi", target.abi.floatAbi},
            {"pointer_bits", target.pointerBits()},
            {"pipelang_int_bits", 64},
            {"byte_order", "little"},
            {"object_format", formatName(target.format)},
            {"triple", target.triple},
            {"llvm_features", target.llvmFeatures}
        }},
        {"environment", {
            {"name", environmentName(target.environment)},
            {"deployment_floor", floor},
            {"board", nullptr},
            {"sysroot", sysroot}
        }},
        {"runtime", {
            {"profile", target.runtimeTriple.empty() ? "scalar-only" : "hosted"},
            {"triple", target.runtimeTriple},
            {"allowed_capabilities", capabilities.allowed()}
        }}
    };
    if (deployment) {
        tools::require(target.name == deployment->backend && !linkDigest.empty(),
            "embedded Linux deployment requires its backend and --link-sdk-sha256");
        description["id"] = deployment->id;
        description["environment"]["board"] = deployment->board;
        description["runtime"]["profile"] = "embedded-linux";
    }
    if (!target.abi.cpu.empty())
        description["machine"]["cpu"] = target.abi.cpu;
    if (!target.abi.soc.empty())
        description["machine"]["soc"] = target.abi.soc;
    if (target.architecture == Architecture::Avr) {
        description["machine"]["return_address_bytes"] = target.abi.isa == "avr6" ? 3 : 2;
        description["machine"]["program_memory"] = "harvard";
    }
    return tools::canonical(description);
}

inline std::string describeRequestedTarget(tools::Arguments& arguments)
{
    const auto name = arguments.take("--target");
    const auto* deployment = linuxDeployment(name);
    const auto backend = name == "host" ? hostTargetName() : std::string_view(name);
    auto target = findTarget(deployment ? deployment->backend : backend);
    const auto services = arguments.optional("--target-capabilities", "none");
    const auto linkDigest = arguments.optional("--link-sdk-sha256");
    const auto sdkVersion = arguments.optional("--macos-sdk-version");
    if (target.environment == TargetEnvironment::MacOS && !linkDigest.empty())
        target.selectMacDeployment(arguments.optional("--macos-deployment-target", "11.0"));
    arguments.finish();
    const auto identity = deployment ? deployment->id : std::string_view{};
    return describeTarget(target, TargetCapabilities(target, {services}, identity), linkDigest, sdkVersion, deployment);
}

struct TargetSelection {
    static constexpr std::size_t maximumBytes = 8192;
    TargetCapabilities capabilities;
    std::string descriptionDigest;
    tools::fs::path description;

    void verifyUnchanged() const
    {
        if (!description.empty())
            tools::require(tools::sha256(tools::readFile(description, maximumBytes)) == descriptionDigest,
                "target description changed during compilation");
    }
};

inline TargetSelection selectCapabilities(const Target& target, tools::Arguments& arguments,
                                          const std::string& linkDigest, const std::string& sdkVersion,
                                          const LinuxDeployment* deployment = nullptr, bool nativeIr = true)
{
    const auto selections = arguments.repeated("--target-capabilities");
    const auto paths = arguments.repeated("--target-description");
    const auto digests = arguments.repeated("--target-description-sha256");
    tools::require(nativeIr || (selections.empty() && paths.empty() && digests.empty()),
        "target capability selection requires native IR compilation");
    tools::require(!deployment || (!paths.empty() && !digests.empty()),
        "embedded Linux deployment requires a pinned target description");
    if (paths.empty() && digests.empty())
        return {TargetCapabilities(target, selections), {}, {}};

    tools::require(paths.size() == 1 && digests.size() == 1 && selections.empty(),
        "select one --target-description with --target-description-sha256 and no --target-capabilities");
    tools::exactHash(digests.front());
    const auto bytes = tools::readFile(paths.front(), TargetSelection::maximumBytes);
    tools::require(tools::sha256(bytes) == digests.front(), "target description SHA-256 mismatch");
    const auto document = tools::parseJson(bytes, TargetSelection::maximumBytes);
    tools::require(document.is_object() && document.contains("runtime") &&
        document.at("runtime").contains("allowed_capabilities"), "missing target runtime capabilities");
    const auto& services = document.at("runtime").at("allowed_capabilities");
    tools::require(services.is_array(), "target runtime capabilities must be an array");
    std::string selection;
    for (const auto& service : services) {
        if (!selection.empty())
            selection += ',';
        selection += tools::text(service, "target capability", 64);
    }
    const auto identity = deployment ? deployment->id : std::string_view{};
    const TargetCapabilities capabilities(target, {selection.empty() ? "none" : selection}, identity);
    // Byte equality also rejects new fields, numeric coercions, duplicate
    // services and noncanonical input before any backend is invoked.
    tools::require(bytes == describeTarget(target, capabilities, linkDigest, sdkVersion, deployment),
        "target description does not match the canonical build settings for " + std::string(deployment ? deployment->id : target.name));
    return {capabilities, digests.front(), paths.front()};
}

}
