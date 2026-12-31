// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace pipelang::models::native_ir {

enum class ObjectFormat { Elf, Coff, MachO, Wasm };
enum class ElfFileType : std::uint16_t { Relocatable = 1, Executable = 2, Shared = 3 };
enum class Architecture { X64, Arm64, RiscV64, RiscV32, X86, Arm32, Avr, Xtensa, Wasm32 };
enum class TargetEnvironment {
    Linux, Windows, MacOS, Freestanding, Browser, WasiPreview1, Restricted,
    Android, IOS, IOSSimulator, FreeBSD
};

struct TargetAbi {
    std::string_view isa;
    std::string_view callingConvention;
    std::string_view floatAbi;
    unsigned pointerBits;
    std::string_view cpu = {};
    // A chip can constrain the ISA without selecting a board or OS.
    std::string_view soc = {};
};

struct Target {
    std::string_view name;
    std::string_view triple;
    ObjectFormat format;
    Architecture architecture;
    TargetEnvironment environment;
    std::string_view extension;
    TargetAbi abi;
    // A target has a bundled application ABI when this triple is present.
    std::string_view runtimeTriple = {};
    // An explicit ISA and calling convention override LLVM's triple defaults.
    std::string_view llvmFeatures = {};
    std::string_view llvmAbi = {};
    std::string_view riscvArch = {};
    // Object-only builds do not select a final application's deployment version.
    std::optional<std::uint32_t> macDeploymentVersion = {};
    // The RV64 Linux runtime currently admits only filesystem and synchronization.
    bool restrictedLinuxServices = false;

    void selectMacDeployment(std::string_view version);

    constexpr unsigned pointerBits() const
    {
        return abi.pointerBits;
    }
};

const Target& findTarget(std::string_view name);
void validateMacSdkVersion(std::string_view version);
std::string_view hostTargetName();
bool matchesElfHeader(std::string_view bytes, const Target& target, ElfFileType type);
bool matchesRv64LinuxLinkInput(std::string_view bytes, const Target& target, ElfFileType type,
                               bool assemblyStartup = false);
bool matchesObjectTarget(std::string_view object, const Target& target);
void validateFreestandingObject(std::string_view object, const Target& target);

}
