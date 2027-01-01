// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Target.hpp"
#include "WasmObject.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <span>
#include <set>
#include <stdexcept>
#include <string>

namespace pipelang::models::native_ir {
namespace {

// Keep readiness identities outside the backend table. An OS reservation
// does not provide a calling convention, sysroot or deployment target.
struct MobileReservation {
    std::string_view name;
    std::string_view platform;
};

constexpr std::array mobileReservations{
    MobileReservation{"rv64-android-reserved", "Android"},
    MobileReservation{"rv64-ios-reserved", "iOS"}
};

constexpr std::array targets{
    Target{"linux-x64", "x86_64-unknown-linux-gnu", ObjectFormat::Elf, Architecture::X64,
           TargetEnvironment::Linux, ".o", {"x86-64", "sysv-lp64", "sse2", 64},
           "x86_64-unknown-linux-gnu"},
    Target{"linux-arm64", "aarch64-unknown-linux-gnu", ObjectFormat::Elf, Architecture::Arm64,
           TargetEnvironment::Linux, ".o", {"aarch64", "aapcs64-lp64", "hard", 64},
           "aarch64-unknown-linux-gnu"},
    // Scalar objects only. The runtime and compiler host require separate qualification.
    Target{"freebsd-x64", "x86_64-unknown-freebsd14.0", ObjectFormat::Elf, Architecture::X64,
           TargetEnvironment::FreeBSD, ".o", {"x86-64", "sysv-lp64", "sse2", 64}},
    Target{"bare-i586", "i586-unknown-none-elf", ObjectFormat::Elf, Architecture::X86,
           TargetEnvironment::Freestanding, ".o", {"i586", "cdecl", "soft", 32, "pentium"},
           {}, "-x87,-mmx,-sse,-sse2,+soft-float"},
    Target{"android-arm64", "aarch64-unknown-linux-android26", ObjectFormat::Elf, Architecture::Arm64,
           TargetEnvironment::Android, ".o", {"aarch64", "arm64-v8a", "hard", 64}},
    Target{"android-x64", "x86_64-unknown-linux-android26", ObjectFormat::Elf, Architecture::X64,
           TargetEnvironment::Android, ".o", {"x86-64", "x86_64", "sse2", 64}},
    Target{"ios-arm64", "arm64-apple-ios16.0.0", ObjectFormat::MachO, Architecture::Arm64,
           TargetEnvironment::IOS, ".o", {"aarch64", "darwin-arm64", "hard", 64}},
    Target{"ios-sim-arm64", "arm64-apple-ios16.0.0-simulator", ObjectFormat::MachO, Architecture::Arm64,
           TargetEnvironment::IOSSimulator, ".o", {"aarch64", "darwin-arm64", "hard", 64}},
    Target{"wasm32-browser", "wasm32-unknown-unknown", ObjectFormat::Wasm, Architecture::Wasm32,
           TargetEnvironment::Browser, ".o", {"wasm32", "wasm-basic-c-abi", "native", 32}},
    Target{"wasm32-wasi", "wasm32-unknown-wasi", ObjectFormat::Wasm, Architecture::Wasm32,
           TargetEnvironment::WasiPreview1, ".o", {"wasm32", "wasm-basic-c-abi", "native", 32}},
    Target{"wasm32-restricted", "wasm32-unknown-unknown", ObjectFormat::Wasm, Architecture::Wasm32,
           TargetEnvironment::Restricted, ".o", {"wasm32", "wasm-basic-c-abi", "native", 32}},
    Target{"xtensa-esp32-none", "xtensa-esp-unknown-elf", ObjectFormat::Elf, Architecture::Xtensa,
           TargetEnvironment::Freestanding, ".o", {"lx6", "windowed", "soft", 32, "esp32", "esp32"}},
    Target{"xtensa-esp8266-none", "xtensa-esp-unknown-elf", ObjectFormat::Elf, Architecture::Xtensa,
           TargetEnvironment::Freestanding, ".o", {"l106", "call0", "soft", 32, "esp8266", "esp8266"}},
    Target{"avr-atmega328p", "avr-unknown-none", ObjectFormat::Elf, Architecture::Avr,
           TargetEnvironment::Freestanding, ".o", {"avr5", "avr-gcc", "soft", 16, "atmega328p"}},
    Target{"avr-atmega2560", "avr-unknown-none", ObjectFormat::Elf, Architecture::Avr,
           TargetEnvironment::Freestanding, ".o", {"avr6", "avr-gcc", "soft", 16, "atmega2560"}},
    Target{"thumbv6m-none", "thumbv6m-none-eabi", ObjectFormat::Elf, Architecture::Arm32,
           TargetEnvironment::Freestanding, ".o", {"armv6-m", "aapcs32", "soft", 32, "cortex-m0plus"}},
    Target{"thumbv7em-none-eabihf", "thumbv7em-none-eabihf", ObjectFormat::Elf, Architecture::Arm32,
           TargetEnvironment::Freestanding, ".o", {"armv7e-m", "aapcs32-vfp", "hard", 32, "cortex-m4"}},
    Target{"linux-armv7-a", "armv7-unknown-linux-gnueabihf", ObjectFormat::Elf, Architecture::Arm32,
           TargetEnvironment::Linux, ".o", {"armv7-a", "aapcs32-vfp", "hard", 32, "cortex-a7"}},
    Target{"linux-i686", "i686-unknown-linux-gnu", ObjectFormat::Elf, Architecture::X86,
           TargetEnvironment::Linux, ".o", {"i686", "sysv-ilp32", "x87", 32}},
#ifdef PIPELANG_QUALIFY_I686
    Target{"linux-i686-sse2-hosted", "i686-unknown-linux-gnu", ObjectFormat::Elf, Architecture::X86,
           TargetEnvironment::Linux, ".o", {"i686+sse2", "sysv-ilp32", "sse2", 32, "pentium4"},
           "i686-unknown-linux-gnu", "+sse2", {}, {}, {}, true},
#endif
    Target{"linux-rv64gc", "riscv64-unknown-linux-gnu", ObjectFormat::Elf, Architecture::RiscV64,
           TargetEnvironment::Linux, ".o", {"rv64gc", "lp64d", "double", 64},
           {}, "+m,+a,+f,+d,+c,+zicsr,+zifencei", "lp64d",
           "rv64i2p1_m2p0_a2p1_f2p2_d2p2_c2p0_zicsr2p0_zifencei2p0"},
    Target{"linux-rv64gc-hosted", "riscv64-unknown-linux-gnu", ObjectFormat::Elf, Architecture::RiscV64,
           TargetEnvironment::Linux, ".o", {"rv64gc", "lp64d", "double", 64},
           "riscv64-unknown-linux-gnu", "+m,+a,+f,+d,+c,+zicsr,+zifencei", "lp64d",
           "rv64i2p1_m2p0_a2p1_f2p2_d2p2_c2p0_zicsr2p0_zifencei2p0", {}, true},
    Target{"rv64imafc-none", "riscv64-unknown-none-elf", ObjectFormat::Elf, Architecture::RiscV64,
           TargetEnvironment::Freestanding, ".o", {"rv64imafc", "lp64f", "single", 64},
           {}, "+m,+a,+f,+c,+zicsr", "lp64f", "rv64i2p1_m2p0_a2p1_f2p2_c2p0_zicsr2p0"},
    Target{"rv32imc-none", "riscv32-unknown-none-elf", ObjectFormat::Elf, Architecture::RiscV32,
           TargetEnvironment::Freestanding, ".o", {"rv32imc", "ilp32", "soft", 32},
           {}, "+m,+c", "ilp32", "rv32i2p1_m2p0_c2p0"},
    // ESP-IDF v5.4.2 toolchain ISA selections. No RTOS or SDK runtime
    // is implied by these freestanding scalar object targets.
    Target{"rv32-c3-none", "riscv32-unknown-none-elf", ObjectFormat::Elf, Architecture::RiscV32,
           TargetEnvironment::Freestanding, ".o", {"rv32imc_zicsr_zifencei", "ilp32", "soft", 32, {}, "esp32c3"},
           {}, "+m,+c,+zicsr,+zifencei", "ilp32", "rv32i2p1_m2p0_c2p0_zicsr2p0_zifencei2p0"},
    Target{"rv32-c6-none", "riscv32-unknown-none-elf", ObjectFormat::Elf, Architecture::RiscV32,
           TargetEnvironment::Freestanding, ".o", {"rv32imac_zicsr_zifencei", "ilp32", "soft", 32, {}, "esp32c6"},
           {}, "+m,+a,+c,+zicsr,+zifencei", "ilp32", "rv32i2p1_m2p0_a2p1_c2p0_zicsr2p0_zifencei2p0"},
    // The packaged Windows runtime is linked with LLVM-MinGW's compiler
    // support, including the GNU ABI stack-probe entry point.
    Target{"windows-x64", "x86_64-pc-windows-msvc", ObjectFormat::Coff, Architecture::X64,
           TargetEnvironment::Windows, ".obj", {"x86-64", "win64-llp64", "sse2", 64},
           "x86_64-w64-windows-gnu"},
    Target{"windows-arm64", "aarch64-pc-windows-msvc", ObjectFormat::Coff, Architecture::Arm64,
           TargetEnvironment::Windows, ".obj", {"aarch64", "winarm64-llp64", "hard", 64},
           "aarch64-w64-windows-gnu"},
    Target{"macos-x64", "x86_64-apple-macosx11.0.0", ObjectFormat::MachO, Architecture::X64,
           TargetEnvironment::MacOS, ".o", {"x86-64", "darwin-x86_64", "sse2", 64},
           "x86_64-apple-macosx11.0.0"},
    Target{"macos-arm64", "arm64-apple-macosx11.0.0", ObjectFormat::MachO, Architecture::Arm64,
           TargetEnvironment::MacOS, ".o", {"arm64", "darwin-arm64", "hard", 64},
           "arm64-apple-macosx11.0.0"}
};

std::uint16_t read16(std::string_view bytes, std::size_t offset)
{
    return static_cast<std::uint16_t>(static_cast<unsigned char>(bytes[offset])) |
           (static_cast<std::uint16_t>(static_cast<unsigned char>(bytes[offset + 1])) << 8);
}

std::uint32_t read32(std::string_view bytes, std::size_t offset)
{
    return static_cast<std::uint32_t>(read16(bytes, offset)) |
           (static_cast<std::uint32_t>(read16(bytes, offset + 2)) << 16);
}

std::uint64_t readElfWord(std::string_view bytes, std::size_t offset, bool wide)
{
    std::uint64_t value = read32(bytes, offset);
    if (wide)
        value |= static_cast<std::uint64_t>(read32(bytes, offset + 4)) << 32;
    return value;
}

enum class RiscVProducer { Llvm, LinuxToolchain, LinuxStartupAssembly };

// Our scalar LLVM backend emits one riscv vendor subsection with one file
// record. Its stack alignment and architecture tags fit single-byte ULEB128.
// Fail closed on other layouts until they have an independent ABI witness.
bool matchesRiscVFile(std::string_view attributes, std::string_view expectedArch, RiscVProducer producer)
{
    constexpr std::string_view vendor("riscv\0", 6);
    constexpr unsigned fileTag = 1;
    constexpr unsigned stackAlignmentTag = 4;
    constexpr unsigned architectureTag = 5;
    if (attributes.size() < 16 || attributes.front() != 'A' ||
        read32(attributes, 1) != attributes.size() - 1 || attributes.substr(5, 6) != vendor ||
        attributes[11] != fileTag || read32(attributes, 12) != attributes.size() - 11)
        return false;
    attributes.remove_prefix(16);
    bool foundAlignment = false;
    bool foundArch = false;
    bool foundPrivilege = false;
    while (!attributes.empty()) {
        const auto tag = attributes.front();
        attributes.remove_prefix(1);
        if (tag == stackAlignmentTag) {
            if (foundAlignment || attributes.empty() || attributes.front() != 16)
                return false;
            foundAlignment = true;
            attributes.remove_prefix(1);
        } else if (tag == architectureTag) {
            const auto length = attributes.find('\0');
            if (foundArch || length == std::string_view::npos)
                return false;
            auto arch = attributes.substr(0, length);
            // GNU binutils also spells out Zmmul, already implied by M.
            constexpr std::string_view multiply = "_zmmul1p0";
            if (producer != RiscVProducer::Llvm && arch.ends_with(multiply))
                arch.remove_suffix(multiply.size());
            if (arch != expectedArch)
                return false;
            foundArch = true;
            attributes.remove_prefix(length + 1);
        } else if (producer != RiscVProducer::Llvm && tag == 8) {
            // glibc and linked static images carry privilege spec 1.11.
            constexpr std::string_view version("\x01\x0a\x0b", 3);
            if (foundPrivilege || !attributes.starts_with(version))
                return false;
            attributes.remove_prefix(version.size());
            foundPrivilege = true;
        } else {
            return false;
        }
    }
    return foundArch && (foundAlignment || producer == RiscVProducer::LinuxStartupAssembly);
}

// LLVM 18 sets identical EABI5 header flags on hard and soft ARM objects.
// Require its single aeabi file record and the selected CPU profile.
// All integer tags and values in this profile use one-byte ULEB128.
bool matchesArmFile(std::string_view attributes, const Target& target)
{
    constexpr std::string_view vendor("aeabi\0", 6);
    constexpr std::string_view conformance("2.09\0", 5);
    const auto processor = target.abi.cpu;
    if (attributes.size() < 16 || attributes.front() != 'A' ||
        read32(attributes, 1) != attributes.size() - 1 || attributes.substr(5, 6) != vendor ||
        attributes[11] != 1 || read32(attributes, 12) != attributes.size() - 11)
        return false;
    attributes.remove_prefix(16);
    if (!attributes.starts_with('\x43') || attributes.substr(1, conformance.size()) != conformance)
        return false;
    attributes.remove_prefix(1 + conformance.size());
    if (!attributes.starts_with('\x05') || attributes.substr(1).find('\0') != processor.size() ||
        attributes.substr(1, processor.size()) != processor)
        return false;
    attributes.remove_prefix(2 + processor.size());

    struct Attribute {
        unsigned char tag;
        unsigned char value;
    };
    constexpr Attribute cortexM0Plus[] = {
        {6, 12}, {7, 'M'}, {8, 0}, {9, 1}, // ARMv6-M, Thumb only, no FP arguments
        {14, 0}, {17, 1}, {20, 1}, {21, 1}, {23, 3}, {24, 1}, {25, 1}, {34, 0}, {38, 1}
    };
    constexpr Attribute cortexM4[] = {
        {6, 13}, {7, 'M'}, {8, 0}, {9, 2}, {10, 6}, // ARMv7E-M, Thumb-2, VFPv4-D16
        {14, 0}, {17, 1}, {20, 1}, {21, 1}, {23, 3}, {24, 1}, {25, 1},
        {27, 1}, {28, 1}, {34, 1}, {36, 1}, {38, 1} // Single precision and VFP arguments
    };
    constexpr Attribute cortexA7[] = {
        {6, 10}, {7, 'A'}, {8, 1}, {9, 2}, {10, 5}, // ARMv7-A, ARM and Thumb-2, VFPv4
        {14, 0}, {17, 1}, {20, 1}, {21, 1}, {23, 3},
        {24, 1}, {25, 1}, {28, 1}, // 8-byte stack alignment and AAPCS VFP arguments
        {30, 1}, {34, 1}, {36, 1}, {38, 1}, {42, 1}, {44, 2}, {68, 3}
    };
    std::span<const Attribute> expected;
    if (processor == "cortex-m0plus" && target.abi.floatAbi == "soft")
        expected = cortexM0Plus;
    else if (processor == "cortex-m4" && target.abi.floatAbi == "hard")
        expected = cortexM4;
    else if (processor == "cortex-a7" && target.abi.floatAbi == "hard")
        expected = cortexA7;
    else
        return false;
    for (const auto [tag, value] : expected) {
        if (attributes.size() < 2 || attributes[0] != tag)
            return false;
        // Tag_ABI_optimization_goals distinguishes debug and release.
        if (attributes[1] != value && !(tag == 30 && attributes[1] == 5))
            return false;
        attributes.remove_prefix(2);
    }
    return attributes.empty();
}

// ARM and RISC-V assign the same processor-specific ELF section type
// to their attributes. Validate the payload according to the machine.
bool matchesProcessorAttributes(std::string_view object, const Target& target,
                                RiscVProducer producer = RiscVProducer::Llvm)
{
    constexpr std::uint32_t attributeSection = 0x70000003;
    const bool wide = target.pointerBits() == 64;
    const auto offset = readElfWord(object, wide ? 40 : 32, wide);
    const auto stride = read16(object, wide ? 58 : 46);
    const auto count = read16(object, wide ? 60 : 48);
    if (stride != (wide ? 64 : 40) || offset > object.size() || count > (object.size() - offset) / stride)
        return false;

    bool found = false;
    for (std::size_t index = 1; index < count; ++index) {
        const auto header = object.substr(offset + index * stride, stride);
        if (read32(header, 4) != attributeSection)
            continue;
        const auto start = readElfWord(header, wide ? 24 : 16, wide);
        const auto size = readElfWord(header, wide ? 32 : 20, wide);
        if (found || start > object.size() || size > object.size() - start)
            return false;
        const auto attributes = object.substr(start, size);
        if (target.architecture == Architecture::Arm32) {
            if (!matchesArmFile(attributes, target))
                return false;
        } else if (!matchesRiscVFile(attributes, target.riscvArch, producer)) {
            return false;
        }
        found = true;
    }
    return found;
}

// System V ELF headers cannot distinguish Android from GNU/Linux or
// freestanding Pentium code from hosted i686. FreeBSD has an OS ABI
// byte but that byte does not identify the selected release.
// Ordinary Linux inputs include external objects and a header-only CRT probe.
bool matchesPlatformMarker(std::string_view object, const Target& target)
{
    constexpr std::string_view androidTag = ".pipelang.android";
    constexpr std::string_view platformTag = ".pipelang.platform";
    const bool hostedI686 = target.name == "linux-i686-sse2-hosted";
    const bool required = hostedI686 || target.environment == TargetEnvironment::Android ||
        target.environment == TargetEnvironment::FreeBSD || !target.abi.soc.empty() ||
        (target.environment == TargetEnvironment::Freestanding && target.architecture == Architecture::X86);
    if (!required && object.find(androidTag) == std::string_view::npos &&
        object.find(platformTag) == std::string_view::npos)
        return true;

    const auto expected = target.environment == TargetEnvironment::Android ? androidTag : platformTag;
    const auto platform = target.abi.soc.empty() ? target.triple : target.abi.soc;
    const auto payload = hostedI686 ? target.name : platform;
    const bool wide = target.pointerBits() == 64;
    const auto table = readElfWord(object, wide ? 40 : 32, wide);
    const auto count = read16(object, wide ? 60 : 48);
    const auto names = read16(object, wide ? 62 : 50);
    const std::size_t stride = wide ? 64 : 40;
    if (read16(object, wide ? 58 : 46) != stride || names == 0 || names >= count ||
        table > object.size() || count > (object.size() - table) / stride)
        return false;

    const auto header = [&](std::size_t index) {
        return object.substr(table + index * stride, stride);
    };
    const auto strings = header(names);
    const auto offset = readElfWord(strings, wide ? 24 : 16, wide);
    const auto length = readElfWord(strings, wide ? 32 : 20, wide);
    if (read32(strings, 4) != 3 || offset > object.size() || length > object.size() - offset)
        return false;
    const auto labels = object.substr(offset, length);
    bool found = false;
    for (std::size_t index = 1; index < count; ++index) {
        const auto section = header(index);
        const auto name = read32(section, 0);
        if (name >= labels.size())
            return false;
        const auto end = labels.substr(name, 32).find('\0');
        if (end == std::string_view::npos)
            continue;
        const auto label = labels.substr(name, end);
        if (label != androidTag && label != platformTag)
            continue;
        const auto start = readElfWord(section, wide ? 24 : 16, wide);
        const auto size = readElfWord(section, wide ? 32 : 20, wide);
        if (!required || label != expected || found || read32(section, 4) != 1 ||
            start > object.size() || size > object.size() - start)
            return false;
        // A relocatable i686 link concatenates the receiver and provider tags.
        // Each contributing object must still declare exactly the same profile.
        if (payload.empty() || size == 0 || size % payload.size() != 0 || (!hostedI686 && size != payload.size()))
            return false;
        for (std::size_t offset = 0; offset < size; offset += payload.size()) {
            if (object.substr(start + offset, payload.size()) != payload)
                return false;
        }
        found = true;
    }
    return required == found;
}

// The same CPU and MH_OBJECT header occur on macOS, iOS and the simulator.
// Decode mach-o/loader.h fields explicitly so cross builds need no Apple headers.
bool matchesMachOPlatform(std::string_view object, const Target& target)
{
    constexpr std::size_t headerSize = 32;
    constexpr std::uint32_t buildVersion = 0x32;
    constexpr std::uint32_t minimumMacOS = 0x24;
    constexpr std::uint32_t minimumIOS = 0x25;
    constexpr std::uint32_t minimumTvOS = 0x2f;
    constexpr std::uint32_t minimumWatchOS = 0x30;
    constexpr std::uint32_t platformMacOS = 1;

    constexpr std::uint32_t platformIOS = 2;
    constexpr std::uint32_t platformIOSSimulator = 7;
    auto expectedPlatform = platformMacOS;
    if (target.environment == TargetEnvironment::IOS)
        expectedPlatform = platformIOS;
    else if (target.environment == TargetEnvironment::IOSSimulator)
        expectedPlatform = platformIOSSimulator;
    else if (target.environment != TargetEnvironment::MacOS)
        return false;
    if (object.size() < headerSize)
        return false;

    const auto count = read32(object, 16);
    const auto size = read32(object, 20);
    if (size > object.size() - headerSize)
        return false;

    auto commands = object.substr(headerSize, size);
    std::optional<std::uint32_t> minimumVersion;
    for (std::uint32_t index = 0; index < count; ++index) {
        if (commands.size() < 8)
            return false;
        const auto command = read32(commands, 0);
        const auto length = read32(commands, 4);
        if (length < 8 || length % 8 != 0 || length > commands.size())
            return false;

        switch (command) {
        case buildVersion:
            // A build_version_command has a 24-byte header and one 8-byte
            // build_tool_version per tool. Compare by division to avoid overflow.
            if (minimumVersion || length < 24 || read32(commands, 8) != expectedPlatform ||
                read32(commands, 20) != (length - 24) / 8)
                return false;
            minimumVersion = read32(commands, 12);
            break;
        case minimumMacOS:
            if (expectedPlatform != platformMacOS || minimumVersion || length != 16)
                return false;
            minimumVersion = read32(commands, 8);
            break;
        case minimumIOS:
        case minimumTvOS:
        case minimumWatchOS:
            return false;
        }
        commands.remove_prefix(length);
    }
    if (expectedPlatform != platformMacOS)
        return commands.empty() && minimumVersion == (16u << 16);
    return commands.empty() && minimumVersion && *minimumVersion != 0 &&
           (!target.macDeploymentVersion || *minimumVersion <= *target.macDeploymentVersion);
}

std::uint32_t packedMacVersion(std::string_view version, const char* diagnostic)
{
    // Both Mach-O version commands encode major, minor and patch as 16.8.8.
    if (version.empty() || version.size() > 24)
        throw std::invalid_argument(diagnostic);

    std::array<std::uint32_t, 3> components{};
    for (std::size_t index = 0; index < components.size(); ++index) {
        const auto separator = version.find('.');
        const auto component = version.substr(0, separator);
        const auto end = component.data() + component.size();
        const auto parsed = std::from_chars(component.data(), end, components[index]);
        const auto limit = index == 0 ? 0xffffu : 0xffu;
        if (parsed.ec != std::errc{} || parsed.ptr != end || components[index] > limit)
            throw std::invalid_argument(diagnostic);
        if (separator == std::string_view::npos)
            break;
        if (index + 1 == components.size())
            throw std::invalid_argument(diagnostic);
        version.remove_prefix(separator + 1);
    }
    if (components[0] == 0)
        throw std::invalid_argument(diagnostic);
    return (components[0] << 16) | (components[1] << 8) | components[2];
}

}

void Target::selectMacDeployment(std::string_view version)
{
    if (environment != TargetEnvironment::MacOS)
        throw std::invalid_argument("macOS tool arguments require a macOS target");
    macDeploymentVersion = packedMacVersion(version,
        "macOS requires a numeric --macos-deployment-target such as 26.0");
}

void validateMacSdkVersion(std::string_view version)
{
    packedMacVersion(version, "macOS requires a numeric --macos-sdk-version such as 15.5");
}

const Target& findTarget(std::string_view name)
{
    const auto selected = std::find_if(targets.begin(), targets.end(), [name](const Target& target) {
        return target.name == name;
    });

    if (selected != targets.end())
        return *selected;

    if (name == "rv64-bare")
        throw std::invalid_argument("unsupported native target 'rv64-bare': K210 board runtime unavailable. "
            "Select rv64imafc-none explicitly for freestanding scalar objects");

    if (name == "xtensa-esp32" || name == "xtensa-esp8266")
        throw std::invalid_argument("unsupported native target '" + std::string(name) +
            "': Xtensa board runtime unavailable. Select " + std::string(name) +
            "-none explicitly for scalar objects with an Xtensa-enabled LLVM backend");

    if (name == "rv32-c3" || name == "rv32-c6")
        throw std::invalid_argument("unsupported native target '" + std::string(name) +
            "': ESP-IDF runtime unavailable. The freestanding scalar profile requires explicit selection of " +
            std::string(name) + "-none");

    for (const auto& reservation : mobileReservations) {
        if (name == reservation.name)
            throw std::invalid_argument("unsupported native target '" + std::string(name) +
                "': " + std::string(reservation.platform) + " RISC-V 64 is reserved for readiness checks. "
                "PipeLang has no registered mobile ABI or SDK for this target. "
                "Linux RISC-V and ARM64 artifacts are incompatible.");
    }
    throw std::invalid_argument("unsupported native target '" + std::string(name) +
        "'; select linux-x64, linux-arm64, windows-x64, windows-arm64, macos-x64, macos-arm64 "
        "linux-rv64gc-hosted or a scalar-only target "
        "(linux-armv7-a, linux-i686, freebsd-x64, bare-i586, linux-rv64gc, rv32imc-none, "
        "rv64imafc-none, xtensa-esp32-none, xtensa-esp8266-none, "
        "rv32-c3-none, rv32-c6-none, thumbv6m-none, thumbv7em-none-eabihf, avr-atmega328p, avr-atmega2560, "
        "wasm32-browser, wasm32-wasi, wasm32-restricted, android-arm64, android-x64, "
        "ios-arm64, ios-sim-arm64)");
}

std::string_view hostTargetName()
{
#if defined(__aarch64__) || defined(_M_ARM64)
# if defined(_WIN32)
    return "windows-arm64";
# elif defined(__APPLE__)
    return "macos-arm64";
# elif defined(__linux__)
    return "linux-arm64";
# endif
#elif defined(__x86_64__) || defined(_M_X64)
# if defined(_WIN32)
    return "windows-x64";
# elif defined(__APPLE__)
    return "macos-x64";
# elif defined(__linux__)
    return "linux-x64";
# endif
#endif

    throw std::runtime_error("this compiler host requires an explicit --target");
}

bool matchesElfHeader(std::string_view bytes, const Target& target, ElfFileType type)
{
    if (target.format != ObjectFormat::Elf || bytes.size() < 52 ||
        !bytes.starts_with("\x7f" "ELF") || bytes[5] != 1 || bytes[6] != 1 ||
        read16(bytes, 16) != static_cast<std::uint16_t>(type) || read32(bytes, 20) != 1)
        return false;

    // Linux accepts the generic System V and GNU OS ABI encodings. The
    // freestanding profile has no OS services and uses only System V.
    if (target.environment == TargetEnvironment::FreeBSD) {
        if (bytes[7] != 9 || bytes[8] != 0)
            return false;
    } else if (bytes[7] != 0 && !(target.environment == TargetEnvironment::Linux && bytes[7] == 3)) {
        return false;
    }
    const bool wide = target.pointerBits() == 64;
    const std::size_t headerSize = wide ? 64 : 52;
    if (bytes.size() < headerSize || bytes[4] != (wide ? 2 : 1) ||
        read16(bytes, wide ? 52 : 40) != headerSize)
        return false;

    const auto machine = read16(bytes, 18);
    const auto flags = read32(bytes, wide ? 48 : 36);
    constexpr std::uint32_t compressed = 0x1;
    constexpr std::uint32_t singleFloat = 0x2;
    constexpr std::uint32_t doubleFloat = 0x4;
    constexpr std::uint16_t riscvMachine = 243;
    switch (target.architecture) {
    case Architecture::Wasm32:
        return false;
    case Architecture::Xtensa:
        return target.environment == TargetEnvironment::Freestanding && target.pointerBits() == 32 &&
               machine == 94 && flags == 0;
    case Architecture::Avr:
        // ELF32 describes the container. SRAM pointers are 16 bits on
        // both parts, while AVR6 pushes a third byte on a call.
        if (target.environment != TargetEnvironment::Freestanding || target.pointerBits() != 16 ||
            type != ElfFileType::Relocatable || machine != 83)
            return false;
        return (target.abi.isa == "avr5" && flags == 0x85) || (target.abi.isa == "avr6" && flags == 0x86);
    case Architecture::Arm32:
        return (target.environment == TargetEnvironment::Linux || target.environment == TargetEnvironment::Freestanding) &&
               target.pointerBits() == 32 &&
               machine == 40 && flags == 0x05000000 && type == ElfFileType::Relocatable;
    case Architecture::X86:
        return (target.environment == TargetEnvironment::Linux || target.environment == TargetEnvironment::Freestanding) &&
               target.pointerBits() == 32 &&
               machine == 3 && flags == 0;
    case Architecture::X64:
        return (target.environment == TargetEnvironment::Linux || target.environment == TargetEnvironment::Android ||
                target.environment == TargetEnvironment::FreeBSD) &&
               wide && machine == 62 && flags == 0;
    case Architecture::Arm64:
        return (target.environment == TargetEnvironment::Linux || target.environment == TargetEnvironment::Android) &&
               wide && machine == 183 && flags == 0;
    case Architecture::RiscV32:
        return target.environment == TargetEnvironment::Freestanding && target.pointerBits() == 32 &&
               machine == riscvMachine && (flags & ~compressed) == 0 &&
               (target.abi.soc.empty() || flags == compressed);
    case Architecture::RiscV64:
        if (target.environment == TargetEnvironment::Freestanding)
            return wide && machine == riscvMachine && flags == (compressed | singleFloat);
        return target.environment == TargetEnvironment::Linux && wide &&
               machine == riscvMachine && (flags & ~compressed) == doubleFloat;
    }
    return false;
}

// Freestanding scalar profiles have no startup services, writable globals or
// support libraries. Check the backend's actual output before publication.
// Non-loadable DWARF, including .debug_frame, stays available to debuggers.
void validateFreestandingObject(std::string_view object, const Target& target)
{
    const bool thumb = target.architecture == Architecture::Arm32;
    const bool avr = target.architecture == Architecture::Avr;
    const bool wide = target.architecture == Architecture::RiscV64;
    if (target.environment != TargetEnvironment::Freestanding ||
        (!thumb && !avr && !wide && target.architecture != Architecture::RiscV32 &&
         target.architecture != Architecture::Xtensa && target.architecture != Architecture::X86) ||
        !matchesElfHeader(object, target, ElfFileType::Relocatable))
        throw std::runtime_error("unsupported freestanding object format");

    const auto reject = [&](std::string_view reason) {
        throw std::runtime_error(std::string(target.name) + " scalar-only profile: " + std::string(reason));
    };
    const std::size_t sectionSize = wide ? 64 : 40;
    const std::size_t symbolSize = wide ? 24 : 16;
    const auto table = readElfWord(object, wide ? 40 : 32, wide);
    const auto count = read16(object, wide ? 60 : 48);
    if (read16(object, wide ? 58 : 46) != sectionSize || table > object.size() ||
        count > (object.size() - table) / sectionSize)
        reject("invalid ELF section table");

    const auto section = [&](std::size_t index) {
        if (index == 0 || index >= count)
            reject("invalid ELF section reference");
        return object.substr(table + index * sectionSize, sectionSize);
    };
    const auto contents = [&](std::string_view header) {
        const auto offset = readElfWord(header, wide ? 24 : 16, wide);
        const auto size = readElfWord(header, wide ? 32 : 20, wide);
        if (offset > object.size() || size > object.size() - offset)
            reject("invalid ELF section extent");
        return object.substr(offset, size);
    };
    const auto strings = [&](std::size_t index) {
        const auto header = section(index);
        if (read32(header, 4) != 3) // SHT_STRTAB
            reject("missing ELF string table");
        return contents(header);
    };
    const auto nameAt = [&](std::string_view names, std::size_t offset) {
        const auto end = names.find('\0', offset);
        if (end == std::string_view::npos)
            reject("invalid ELF name");
        return names.substr(offset, end - offset);
    };

    constexpr std::uint32_t executableCode = 0x6; // SHF_ALLOC | SHF_EXECINSTR
    constexpr std::uint32_t runtimeFlags = 0x407; // WRITE, ALLOC, EXECINSTR, TLS
    const auto names = strings(read16(object, wide ? 62 : 50));
    std::size_t textIndex = 0;
    std::size_t exceptionIndex = 0;
    std::size_t literalIndex = 0;
    std::size_t symbolIndex = 0;
    std::string_view symbols;
    std::string_view symbolNames;
    for (std::size_t index = 1; index < count; ++index) {
        const auto header = section(index);
        const auto type = read32(header, 4);
        const auto flags = readElfWord(header, 8, wide);
        const auto name = nameAt(names, read32(header, 0));
        if (thumb && name == ".ARM.exidx") {
            // LLVM emits one pair per function even for nounwind. Only
            // EXIDX_CANTUNWIND may accompany this profile's code.
            constexpr std::uint32_t armExceptionIndex = 0x70000001;
            constexpr std::uint32_t allocatedLinkOrder = 0x82;
            const auto entries = contents(header);
            if (exceptionIndex || type != armExceptionIndex || flags != allocatedLinkOrder ||
                entries.empty() || entries.size() % 8 != 0)
                reject("invalid ARM exception index");
            for (std::size_t offset = 0; offset < entries.size(); offset += 8) {
                if (read32(entries, offset + 4) != 1)
                    reject("ARM scalar functions cannot require unwinding");
            }
            exceptionIndex = index;
        } else if (target.architecture == Architecture::Xtensa && name == ".literal") {
            const auto words = contents(header);
            if (literalIndex || type != 1 || flags != executableCode || read32(header, 32) != 4 ||
                words.empty() || words.size() % 4 != 0 || words.find_first_not_of('\0') != std::string_view::npos)
                reject("invalid Xtensa literal storage");
            literalIndex = index;
        } else if ((flags & runtimeFlags) != 0) {
            if (name != ".text" || type != 1 || flags != executableCode || textIndex || contents(header).empty())
                reject("unexpected runtime section " + std::string(name));
            textIndex = index;
        }
        if (type == 2) { // SHT_SYMTAB
            symbolIndex = index;
            if (!symbols.empty() || readElfWord(header, wide ? 56 : 36, wide) != symbolSize)
                reject("invalid ELF symbol table");
            symbols = contents(header);
            if (symbols.size() < 2 * symbolSize || symbols.size() % symbolSize != 0 ||
                symbols.substr(0, symbolSize) != std::string(symbolSize, '\0'))
                reject("invalid ELF symbol records");
            symbolNames = strings(read32(header, wide ? 40 : 24));
        } else if (type == 6 || type == 11 || type == 14 || type == 15 || type == 16) {
            reject("unexpected dynamic or startup section " + std::string(name));
        }
    }
    if (!textIndex || symbols.empty())
        reject("expected code and a symbol table");
    if (thumb && (!exceptionIndex || read32(section(exceptionIndex), 24) != textIndex))
        reject("expected an ARM exception index linked to code");

    bool exportedFunction = false;
    std::set<std::uint32_t> localFunctions;
    for (auto offset = symbolSize; offset < symbols.size(); offset += symbolSize) {
        const auto symbol = symbols.substr(offset, symbolSize);
        const auto index = read16(symbol, wide ? 6 : 14);
        const auto info = symbol[wide ? 4 : 12];
        const auto name = nameAt(symbolNames, read32(symbol, 0));
        if (index == 0)
            reject("unavailable external symbol " + std::string(name));
        if (index == 0xfff1 && info == 4) // Local absolute STT_FILE
            continue;
        // LLVM defines these local absolute register aliases even when
        // the function has no data storage or external dependencies.
        if (avr && index == 0xfff1 && info == 0 && read32(symbol, 8) == 0) {
            const auto value = read32(symbol, 4);
            if ((name == "__tmp_reg__" && value == 0) || (name == "__zero_reg__" && value == 1) ||
                (name == "__SREG__" && value == 0x3f) || (name == "__SP_H__" && value == 0x3e) ||
                (name == "__SP_L__" && value == 0x3d))
                continue;
            if (target.abi.isa == "avr6" && ((name == "__EIND__" && value == 0x3c) ||
                (name == "__RAMPZ__" && value == 0x3b)))
                continue;
        }
        if (index >= count)
            reject("unsupported ELF symbol storage " + std::string(name));
        if (index == textIndex && (info == 0x12 || (literalIndex && info == 2)) && !name.empty()) {
            if (thumb && (read32(symbol, 4) & 1) == 0)
                reject("expected a Thumb entry point");
            if (target.architecture == Architecture::Xtensa) {
                // Espressif LLVM emits identical ELF flags for the two ABIs.
                // A windowed function must open its register window with ENTRY a1.
                const auto code = contents(section(textIndex));
                const auto start = read32(symbol, 4);
                const auto size = read32(symbol, 8);
                if (start >= code.size() || size < 2 || size > code.size() - start)
                    reject("invalid Xtensa function extent");
                const bool windowed = size >= 3 && code[start] == 0x36 && (code[start + 1] & 15) == 1;
                if (windowed != (target.abi.callingConvention == "windowed"))
                    reject("Xtensa entry does not match the selected calling convention");
                if (info == 2)
                    localFunctions.insert(start);
            }
            if (info == 0x12)
                exportedFunction = true;
        }
    }
    if (!exportedFunction)
        reject("missing exported scalar function");
    // Espressif LLVM uses L32R and an indirect call even for local helpers.
    // Admit only a zero-filled table of relocations to known local functions.
    if (literalIndex) {
        const auto words = contents(section(literalIndex));
        bool foundTable = false;
        std::set<std::uint32_t> references;
        for (std::size_t index = 1; index < count; ++index) {
            const auto header = section(index);
            const auto type = read32(header, 4);
            if (type != 4 && type != 9) // SHT_RELA or SHT_REL
                continue;
            const auto destination = read32(header, 28);
            if (destination != literalIndex && destination != textIndex)
                continue;
            const auto entries = contents(header);
            if (type != 4 || read32(header, 24) != symbolIndex || read32(header, 36) != 12 ||
                entries.size() % 12 != 0)
                reject("invalid Xtensa call relocation table");
            if (destination == literalIndex) {
                if (foundTable || entries.size() / 12 != words.size() / 4)
                    reject("incomplete Xtensa literal relocations");
                foundTable = true;
            }
            for (std::size_t offset = 0; offset < entries.size(); offset += 12) {
                const auto position = read32(entries, offset);
                const auto info = read32(entries, offset + 4);
                const auto addend = read32(entries, offset + 8);
                const auto ordinal = info >> 8;
                if (ordinal >= symbols.size() / symbolSize)
                    reject("invalid Xtensa relocation symbol");
                const auto symbol = symbols.substr(ordinal * symbolSize, symbolSize);
                if (symbol[12] != 3 || read32(symbol, 4) != 0)
                    reject("expected Xtensa section symbol");
                if (destination == literalIndex) {
                    // R_XTENSA_32 against .text + local function offset.
                    if ((info & 255) != 1 || read16(symbol, 14) != textIndex ||
                        position != offset / 12 * 4 || !localFunctions.contains(addend))
                        reject("invalid Xtensa local function literal");
                } else {
                    // R_XTENSA_SLOT0_OP against a word in .literal.
                    const auto code = contents(section(textIndex));
                    if ((info & 255) != 20 || read16(symbol, 14) != literalIndex ||
                        addend % 4 != 0 || addend >= words.size() ||
                        position >= code.size() || code.size() - position < 3 || (code[position] & 15) != 1)
                        reject("invalid Xtensa literal load");
                    references.insert(addend);
                }
            }
        }
        if (!foundTable || references.size() != words.size() / 4)
            reject("unbound Xtensa literal");
    }
}

bool matchesRv64LinuxLinkInput(std::string_view bytes, const Target& target, ElfFileType type,
                               bool assemblyStartup)
{
    if (target.architecture != Architecture::RiscV64 || target.environment != TargetEnvironment::Linux ||
        !matchesElfHeader(bytes, target, type))
        return false;
    const auto producer = assemblyStartup ? RiscVProducer::LinuxStartupAssembly : RiscVProducer::LinuxToolchain;
    return matchesProcessorAttributes(bytes, target, producer) &&
           (type != ElfFileType::Relocatable || matchesPlatformMarker(bytes, target));
}

bool matchesObjectTarget(std::string_view object, const Target& target)
{
    const bool arm64 = target.architecture == Architecture::Arm64;
    switch (target.format) {
    case ObjectFormat::Wasm:
        return target.architecture == Architecture::Wasm32 && target.pointerBits() == 32 &&
               matchesWasmScalarObject(object, target.name);
    case ObjectFormat::Elf: {
        if (!matchesElfHeader(object, target, ElfFileType::Relocatable))
            return false;
        if (arm64 || target.architecture == Architecture::X64 || target.architecture == Architecture::X86 ||
            target.architecture == Architecture::Xtensa)
            return matchesPlatformMarker(object, target);
        if (target.architecture == Architecture::RiscV32 || target.architecture == Architecture::RiscV64)
            return matchesProcessorAttributes(object, target) && matchesPlatformMarker(object, target);
        if (target.architecture == Architecture::Arm32)
            return matchesProcessorAttributes(object, target);
        return true;
    }
    case ObjectFormat::Coff:
        // Standard COFF header, with sections and no PE optional header.
        return (arm64 || target.architecture == Architecture::X64) &&
               target.environment == TargetEnvironment::Windows &&
               object.size() >= 20 && read16(object, 0) == (arm64 ? 0xaa64 : 0x8664) &&
               read16(object, 2) != 0 && read16(object, 16) == 0 && (read16(object, 18) & 0x0002) == 0;
    case ObjectFormat::MachO:
        // Little-endian Mach-O 64-bit slice, with MH_OBJECT file type.
        // arm64e has its own ABI despite using the same CPU type.
        return (arm64 || target.architecture == Architecture::X64) &&
               object.size() >= 32 && read32(object, 0) == 0xfeedfacf &&
               (!arm64 || read32(object, 8) == 0) &&
               read32(object, 4) == (arm64 ? 0x0100000c : 0x01000007) && read32(object, 12) == 1 &&
               matchesMachOPlatform(object, target);
    }

    return false;
}

}
