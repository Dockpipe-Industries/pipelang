// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../../support/profiling/CompilerProfile.hpp"
#include "ApplicationLink.hpp"
#include "LinuxDeployment.hpp"
#include "RuntimeArchive.hpp"
#include "NativeDependencySet.hpp"
#include "NativeLinkedSignatures.hpp"
#include "../NativeDependencySignature.hpp"
#include "../../sdk-tools/manifest.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <span>
#include <stdexcept>
#ifdef _WIN32
#include <sys/utime.h>
#else
#include <utime.h>
#endif

namespace pipelang::models::native_ir {
namespace {

using namespace tools;

struct LinkInputs {
    std::span<const char* const> startup;
    std::span<const char* const> libraries;
    std::span<const char* const> termination;
    std::string_view directory;
};

constexpr std::array linuxStartup{"crt1.o", "crti.o", "crtbeginT.o"};
constexpr std::array linuxLibraries{"libpipelang_native_app_runtime.a", "libstdc++.a", "libgcc.a", "libgcc_eh.a", "libc.a"};
constexpr std::array i686Libraries{"libpipelang_native_app_runtime.a", "libstdc++.a", "libgcc.a",
                                    "libgcc_eh.a", "libc.a", "libm.a", "libatomic.a"};
constexpr std::array linuxTermination{"crtend.o", "crtn.o"};
constexpr std::array linuxSharedStartup{"crt1.o", "crti.o", "crtbegin.o"};
constexpr std::array linuxSharedLibraries{"libc.so.6"};
// A native archive can reference the C++ ABI, unwinder or math library
// directly. Resolve them exclusively from the pinned host-ABI SDK.
constexpr std::array linuxProviderLibraries{"libstdc++.so.6", "libgcc_s.so.1", "libm.so.6"};
// glibc's public libc.so linker script also selects this archive for
// symbols such as atexit. Never load the host script or its absolute paths.
constexpr auto linuxNonsharedLibc = "libc_nonshared.a";
constexpr auto linuxSharedRuntimeName = "libpipelang_native_app_runtime.so.19";
constexpr std::array windowsStartup{"crt2.o", "crtbegin.o"};
constexpr auto windowsLibraries(const char* builtins)
{
    return std::array{"libpipelang_native_app_runtime.a", "libc++.a", "libmingw32.a", builtins,
                      "libunwind.a", "libmoldname.a", "libmingwex.a", "libmsvcrt.a", "libpthread.a",
                      "libadvapi32.a", "libshell32.a", "libuser32.a", "libkernel32.a"};
}
constexpr auto windowsX64Libraries = windowsLibraries("libclang_rt.builtins-x86_64.a");
constexpr auto windowsArm64Libraries = windowsLibraries("libclang_rt.builtins-aarch64.a");
constexpr std::array windowsTermination{"crtend.o"};
constexpr std::array macLibraries{"libpipelang_native_app_runtime.a"};
constexpr std::string_view staticRuntimeName = "libpipelang_native_app_runtime.a";
void stageRuntime(const fs::path& source, const fs::path& destination, const Target& target)
{
    constexpr std::size_t maximumArchiveBytes = 64U << 20;
    const auto bytes = readFile(source, maximumArchiveBytes);
    runtime_archive::check(bytes, target);
    atomicWrite(destination, bytes);
}

LinkInputs inputsFor(const Target& target, bool linuxSharedRuntime)
{
    if (target.format == ObjectFormat::Coff) {
        const auto& libraries = target.architecture == Architecture::Arm64 ? windowsArm64Libraries : windowsX64Libraries;
        return {windowsStartup, libraries, windowsTermination, "link"};
    }
    if (target.format == ObjectFormat::MachO)
        return {{}, macLibraries, {}, ""};
    if (linuxSharedRuntime)
        return {linuxSharedStartup, linuxSharedLibraries, linuxTermination, ""};
    if (target.name == "linux-i686-sse2-hosted")
        return {linuxStartup, i686Libraries, linuxTermination, ""};
    return {linuxStartup, linuxLibraries, linuxTermination, ""};
}

class LinkStage {
public:
    explicit LinkStage(fs::path location) : path(std::move(location))
    {
        require(fs::create_directory(path), "cannot reserve native publication path: " + path.string());
    }

    ~LinkStage()
    {
        if (preserved_)
            return;
        std::error_code error;
        fs::remove_all(path, error);
    }

    LinkStage(const LinkStage&) = delete;
    LinkStage& operator=(const LinkStage&) = delete;
    void preserve() noexcept { preserved_ = true; }
    const fs::path path;

private:
    bool preserved_ = false;
};

class LinkDirectory {
public:
    explicit LinkDirectory(const fs::path& directory) : previous_(fs::current_path())
    {
        fs::current_path(directory);
    }

    ~LinkDirectory()
    {
        std::error_code error;
        fs::current_path(previous_, error);
    }

    LinkDirectory(const LinkDirectory&) = delete;
    LinkDirectory& operator=(const LinkDirectory&) = delete;

private:
    fs::path previous_;
};

fs::path publicationPath(const fs::path& output, bool directory = false)
{
    const auto path = fs::absolute(output).lexically_normal();
    require(!path.filename().empty() && fs::is_directory(path.parent_path()),
            "native output requires an existing parent directory");
    const auto destination = fs::canonical(path.parent_path()) / path.filename();
    if (fs::exists(destination) || symbolicPath(destination)) {
        if (directory)
            require(!symbolicPath(destination) && fs::is_directory(destination),
                    "native symbols must replace an ordinary directory: " + destination.string());
        else
            regularFile(destination);
    }
    return destination;
}

bool matchesGeneratedDsymMember(const fs::directory_entry& member, const fs::path& bundle,
                                const fs::path& generated)
{
    if (generated.empty() || symbolicPath(member.path()))
        return false;
    const auto counterpart = generated / member.path().lexically_relative(bundle);
    return !symbolicPath(counterpart) &&
        ((member.is_directory() && fs::is_directory(counterpart)) ||
         (member.is_regular_file() && fs::is_regular_file(counterpart)));
}

void validateDsymDestination(const fs::path& bundle, const fs::path& executableName,
                             const fs::path& generated = {})
{
    if (!fs::exists(bundle) && !symbolicPath(bundle))
        return;

    const auto contents = bundle / "Contents";
    const auto resources = contents / "Resources";
    const auto dwarf = resources / "DWARF";
    for (const auto& directory : {bundle, contents, resources, dwarf}) {
        if (fs::exists(directory) || symbolicPath(directory))
            require(!symbolicPath(directory) && fs::is_directory(directory),
                    "native dSYM requires an ordinary directory: " + directory.string());
    }

    const auto propertyList = contents / "Info.plist";
    const auto debugFile = dwarf / executableName;
    bool hasSymbols = false;
    for (const auto& member : {propertyList, debugFile}) {
        if (fs::exists(member) || symbolicPath(member)) {
            regularFile(member);
            hasSymbols = true;
        }
    }
    // The initial check has no staged bundle for comparison. Recheck all
    // existing members while holding the publication reservations.
    if (hasSymbols && generated.empty())
        return;

    for (const auto& entry : fs::recursive_directory_iterator(bundle)) {
        const auto& path = entry.path();
        require(path == contents || path == resources || path == dwarf ||
                path == propertyList || path == debugFile || matchesGeneratedDsymMember(entry, bundle, generated),
                "native dSYM contains an unexpected file: " + path.string());
    }
}

bool matchesMachOHeader(std::string_view bytes, const Target& target, std::string_view fileType)
{
    const auto cpu = target.architecture == Architecture::Arm64 ?
        std::string_view("\x0c\0\0\x01", 4) : std::string_view("\x07\0\0\x01", 4);
    return bytes.starts_with("\xcf\xfa\xed\xfe") && bytes.substr(4, 4) == cpu &&
           bytes.substr(12, 4) == fileType;
}

struct LinuxLinkerSettings {
    const char* machine;
    const char* interpreter;
};

LinuxLinkerSettings linuxLinkerSettings(const Target& target)
{
    switch (target.architecture) {
    case Architecture::X86:
        return {"elf_i386", "/lib/ld-linux.so.2"};
    case Architecture::X64:
        return {"elf_x86_64", "/lib64/ld-linux-x86-64.so.2"};
    case Architecture::Arm64:
        return {"aarch64linux", "/lib/ld-linux-aarch64.so.1"};
    case Architecture::RiscV64:
        return {"elf64lriscv", "/lib/ld-linux-riscv64-lp64d.so.1"};
    default:
        throw std::invalid_argument("no Linux linker settings for " + std::string(target.name));
    }
}

void checkSharedLibrary(const fs::path& library, const Target& target)
{
    if (target.architecture == Architecture::RiscV64) {
        require(matchesRv64LinuxLinkInput(readFile(library, 64U << 20), target, ElfFileType::Shared),
                "RV64 Linux shared library ABI mismatch: " + library.filename().string());
        return;
    }
    std::array<char, 64> header{};
    std::ifstream stream(library, std::ios::binary);
    require(static_cast<bool>(stream.read(header.data(), header.size())) &&
                matchesElfHeader(std::string_view(header.data(), header.size()), target, ElfFileType::Shared),
            "Linux shared link SDK input is not an ELF64 shared library for " +
                std::string(target.name) + ": " + library.filename().string());
}

void checkExecutable(const fs::path& executable, const Target& target)
{
    regularFile(executable);
    require(fs::file_size(executable) <= (64U << 20), "native executable exceeds its size limit");
    std::array<char, 64> header{};
    std::ifstream stream(executable, std::ios::binary);
    require(static_cast<bool>(stream.read(header.data(), header.size())),
            "native linker produced a truncated executable");
    const std::string_view bytes(header.data(), header.size());
    if (target.format == ObjectFormat::Coff) {
        require(bytes.starts_with("MZ"), "native linker did not produce a Windows executable");
        std::uint32_t offset = 0;
        for (unsigned index = 0; index < 4; ++index)
            offset |= static_cast<std::uint32_t>(static_cast<unsigned char>(header[60 + index])) << (8 * index);
        std::array<char, 26> pe{};
        stream.seekg(offset);
        const auto machine = target.architecture == Architecture::Arm64 ?
            std::string_view("PE\0\0\x64\xaa", 6) : std::string_view("PE\0\0\x64\x86", 6);
        require(static_cast<bool>(stream.read(pe.data(), pe.size())) &&
                std::string_view(pe.data(), 6) == machine &&
                (static_cast<unsigned char>(pe[22]) & 2) != 0 &&
                std::string_view(pe.data() + 24, 2) == std::string_view("\x0b\x02", 2),
                "native linker did not produce a PE32+ executable for " + std::string(target.name));
    } else if (target.format == ObjectFormat::MachO) {
        require(matchesMachOHeader(bytes, target, std::string_view("\x02\0\0\0", 4)),
                "native linker did not produce a Mach-O executable for " + std::string(target.name));
    } else {
        if (target.architecture == Architecture::RiscV64)
            require(matchesRv64LinuxLinkInput(readFile(executable, 64U << 20), target, ElfFileType::Executable),
                    "RV64 Linux executable ABI mismatch");
        require(matchesElfHeader(bytes, target, ElfFileType::Executable),
                "native linker did not produce an ELF" + std::to_string(target.pointerBits()) +
                " executable for " + std::string(target.name));
    }
}

void publishWithSymbols(const fs::path& executable, const fs::path& output,
                        const fs::path& symbols, const fs::path& symbolOutput, bool directory)
{
    // The reservations serialize publishers of either member of the pair.
    auto executableLock = output;
    executableLock += ".pipelang-publish";
    auto symbolLock = symbolOutput;
    symbolLock += ".pipelang-publish";
    const LinkStage executableReservation(std::move(executableLock));
    LinkStage symbolReservation(std::move(symbolLock));
    if (directory)
        validateDsymDestination(symbolOutput, output.filename(), symbols);
    const auto previousSymbols = symbolReservation.path / "previous";
    const auto newSymbols = symbolReservation.path / "new";
    const bool replacingSymbols = fs::exists(symbolOutput);
    if (directory) {
        fs::rename(symbols, newSymbols);
        if (replacingSymbols)
            fs::rename(symbolOutput, previousSymbols);
    } else {
        fs::copy_file(symbols, newSymbols);
        if (replacingSymbols) {
            regularFile(symbolOutput);
            fs::copy_file(symbolOutput, previousSymbols);
        }
    }
    bool publishedSymbols = false;
    try {
        fs::rename(newSymbols, symbolOutput);
        publishedSymbols = true;
        fs::rename(executable, output);
    } catch (...) {
        if (!directory && !publishedSymbols)
            throw;
        std::error_code rollback;
        if (directory && publishedSymbols)
            fs::rename(symbolOutput, newSymbols, rollback);
        if (!rollback && replacingSymbols)
            fs::rename(previousSymbols, symbolOutput, rollback);
        else if (!directory && publishedSymbols)
            fs::remove(symbolOutput, rollback);
        if (rollback) {
            symbolReservation.preserve();
            throw std::runtime_error("could not restore symbol publication at " + symbolOutput.string() +
                "; staged symbols remain at " + symbolReservation.path.string() + ": " + rollback.message());
        }
        throw;
    }
}

void publishSharedRuntime(const fs::path& staged, const fs::path& destination, const std::string& digest)
{
    require(fileHash(staged) == digest, "Linux shared runtime staging changed during linking");
    // An already published executable may load this name. Publish a new
    // directory entry without replacing a runtime another app depends on.
    std::error_code error;
    fs::create_hard_link(staged, destination, error);
    if (!error)
        return;
    require(error == std::errc::file_exists,
            "cannot publish Linux shared runtime at " + destination.string() + ": " + error.message());
    require(fileHash(destination) == digest,
            "Linux shared runtime at the destination differs from the pinned SDK: " + destination.string());
}

void normalizeObjectTime(const fs::path& path)
{
    constexpr std::int64_t objectTime = 946684800;
#ifdef _WIN32
    __utimbuf64 time{objectTime, objectTime};
    const auto result = _wutime64(path.c_str(), &time);
#else
    const utimbuf time{objectTime, objectTime};
    const auto result = utime(path.c_str(), &time);
#endif
    require(result == 0, "cannot normalize Mach-O debug map input time: " + path.string());
}

}

void publishHostedDependencies(const Target& target, const tools::fs::path& linker,
                               const tools::fs::path& output, std::string_view object,
                               std::string_view hostSymbol,
                               const std::function<void()>& verifySources,
                               const NativeDependencySet& dependencies,
                               const std::set<std::string>& operations)
{
    // An unlinked host object would let a later link silently substitute
    // providers after their archive checksums and signatures were checked.
    require(linker.is_absolute(), "hosted native dependencies require an absolute --linker");
    const auto executable = nativeExecutable(linker);
    const auto destination = publicationPath(output);
    dependencies.verifySources(destination);
    const LinkStage stage(destination.parent_path() / (".pipelang-host-" + uniqueName()));
    atomicWrite(stage.path / "receiver.o", object);
    const bool mac = target.format == ObjectFormat::MachO;
    const bool arm = target.architecture == Architecture::Arm64;
    std::vector<std::string> command{executable.string()};
    if (mac) {
        // Hosted receivers use the macOS 11 object triples. No executable
        // SDK is selected here. Darwin ld searches archive inputs repeatedly.
        command.insert(command.end(), {"-arch", arm ? "arm64" : "x86_64", "-r",
            "-platform_version", "macos", "11.0", "0.0", "-o", "bound.o", "receiver.o"});
    } else {
        require(target.format == ObjectFormat::Elf && target.environment == TargetEnvironment::Linux &&
                (arm || target.architecture == Architecture::X64 || target.name == "linux-i686-sse2-hosted"),
                "hosted native dependency binding is unavailable for " + std::string(target.name));
        command.insert(command.end(), {"-m", linuxLinkerSettings(target).machine,
            "-r", "--build-id=none", "-o", "bound.o", "receiver.o", "--start-group"});
    }
    for (const auto& archive : dependencies.stage(stage.path / "dependencies"))
        command.push_back(archive.generic_string());
    if (!mac)
        command.push_back("--end-group");
    const auto result = [&] {
        const LinkDirectory directory(stage.path);
        const profiling::Span phase(profiling::Phase::Linking);
        return process(command);
    }();
    require(result.exit == 0 && result.diagnostic.empty(),
        "hosted dependency link failed for " + std::string(target.name) + ": " + result.diagnostic);

    const auto linked = stage.path / "bound.o";
    regularFile(linked);
    const auto bytes = readFile(linked, 64U << 20);
    require(matchesObjectTarget(bytes, target), "hosted dependency link returned an invalid relocatable object");
    if (mac)
        verifyMachHostedDependencies(object, bytes, hostSymbol, operations);
    else
        verifyNativeLinkedSignatures(object, linked, operations);
    dependencies.verifySources(destination);
    verifySources();
    atomicWrite(destination, bytes);
}

ApplicationLink::ApplicationLink(const Target& target, const fs::path& sdk, std::string digest,
                                 const fs::path& linker, const fs::path& output, const fs::path& symbols,
                                 MacApplicationTools mac, const fs::path& resourceBudget, bool linuxSharedRuntime,
                                 const LinuxDeployment* deployment)
    : target_(target), digest_(std::move(digest)), output_(publicationPath(output)), mac_(std::move(mac)),
      linuxSharedRuntime_(linuxSharedRuntime), deployment_(deployment)
{
    require(!target.runtimeTriple.empty(), "--executable is unavailable for " + std::string(target.name));
    require(!linuxSharedRuntime_ || target.name != "linux-i686-sse2-hosted",
            "linux-i686-sse2-hosted requires a static runtime");
    if (linuxSharedRuntime_)
        require(target_.format == ObjectFormat::Elf, "--linux-shared-runtime requires a Linux target");
    if (target_.format == ObjectFormat::Elf)
        require(output_.filename() != linuxSharedRuntimeName,
                "Linux executable output cannot have the installed shared runtime name");
    require(sdk.is_absolute() && linker.is_absolute(),
            "--link-sdk and --linker must be absolute paths");
    if (target_.format == ObjectFormat::Coff) {
        require(output_.extension() == ".exe", "Windows executable output must use .exe");
        symbols_ = publicationPath(symbols.empty() ? fs::path(output_).replace_extension(".pdb") : symbols);
        require(symbols_.extension() == ".pdb", "--pdb output must use .pdb");
    } else {
        require(symbols.empty(), "--pdb requires Windows executable output");
    }
    if (target_.format == ObjectFormat::MachO) {
        require(mac_.sysroot.is_absolute() && mac_.dsymutil.is_absolute(),
                "macOS requires absolute --macos-sysroot and --dsymutil paths");
        validateMacSdkVersion(mac_.sdkVersion);
        if (mac_.deploymentTarget.empty())
            mac_.deploymentTarget = "11.0";
        target_.selectMacDeployment(mac_.deploymentTarget);
        mac_.sysroot = fs::canonical(mac_.sysroot);
        regularFile(fs::canonical(mac_.sysroot / "usr/lib/libSystem.tbd"));
        regularFile(fs::canonical(mac_.sysroot / "usr/lib/libc++.tbd"));
        mac_.dsymutil = nativeExecutable(mac_.dsymutil);
        regularFile(fs::canonical(mac_.dsymutil));
        auto bundle = output_;
        bundle += ".dSYM";
        symbols_ = publicationPath(bundle, true);
        validateDsymDestination(symbols_, output_.filename());
    } else {
        require(mac_.sysroot.empty() && mac_.sdkVersion.empty() && mac_.dsymutil.empty() &&
                mac_.deploymentTarget.empty(), "macOS tool arguments require a macOS target");
    }
    if (!resourceBudget.empty() && (!symbols_.empty() || linuxSharedRuntime_)) {
        const auto profile = fs::weakly_canonical(resourceBudget);
        require(profile != symbols_ &&
                (!linuxSharedRuntime_ || profile != output_.parent_path() / linuxSharedRuntimeName),
                "native output cannot overwrite the resource budget profile");
        if (target_.format == ObjectFormat::MachO && fs::is_directory(symbols_)) {
            // Compare directory identity on both case-sensitive and case-insensitive volumes.
            for (auto parent = profile.parent_path(); parent != parent.root_path(); parent = parent.parent_path()) {
                require(!fs::equivalent(parent, symbols_),
                        "native output cannot overwrite the resource budget profile");
            }
        }
    }

    sdk_ = fs::canonical(sdk);
    // LLVM selects its linker flavor using the invoked filename.
    linker_ = nativeExecutable(linker);
    require(fs::is_directory(sdk_), "--link-sdk must identify a directory");
    regularFile(fs::canonical(linker_));
    sdkDetails_ = verifySdk();
}

ApplicationLink::SdkDetails ApplicationLink::verifySdk() const
{
    const auto manifest = verifyManifest(sdk_, sdk_ / "link-sdk.json", digest_, ManifestHashing::Parallel);
    // Bind the marker to the verified inventory, including the final recheck.
    // A loose file beside an otherwise generic kit cannot opt into a board.
    std::string marker;
    for (const auto& file : manifest.at("files"))
        if (file.at("path") == "pipelang-deployment.json")
            marker = file.at("sha256").get<std::string>();
    if (deployment_) {
        require(target_.name == deployment_->backend && marker == deployment_->manifestEntryDigest(),
                "link SDK does not match embedded Linux deployment " + std::string(deployment_->id));
    } else {
        require(marker.empty(), "board link SDK requires an explicit embedded Linux deployment");
    }
    SdkDetails details;
    std::set<std::string> files;
    for (const auto& entry : manifest.at("files")) {
        const auto path = entry.at("path").get<std::string>();
        files.insert(path);
        if (linuxSharedRuntime_ && path == linuxSharedRuntimeName)
            details.sharedRuntimeDigest = entry.at("sha256").get<std::string>();
    }
    const auto inputs = inputsFor(target_, linuxSharedRuntime_);
    for (const auto group : {inputs.startup, inputs.libraries, inputs.termination}) {
        for (const auto* name : group) {
            const auto path = (fs::path(inputs.directory) / name).generic_string();
            require(files.contains(path), "native link SDK manifest omits " + path);
        }
    }
    if (target_.name == "linux-i686-sse2-hosted") {
        // Debian startup and support libraries use the Linux ILP32 ABI.
        // Only the PipeLang runtime itself must carry the SSE2 profile marker.
        const auto& system = findTarget("linux-i686");
        for (const auto group : {inputs.startup, inputs.termination}) {
            for (const auto* name : group)
                require(matchesObjectTarget(readFile(sdk_ / name, 1U << 20), system),
                        "i686 Linux startup ABI mismatch: " + std::string(name));
        }
        for (const auto* name : inputs.libraries) {
            if (std::string_view(name) != staticRuntimeName)
                runtime_archive::check(readFile(sdk_ / name, 64U << 20), system);
        }
    } else if (target_.architecture == Architecture::RiscV64) {
        for (const auto group : {inputs.startup, inputs.termination}) {
            for (const auto* name : group) {
                const auto bytes = readFile(sdk_ / name, 1U << 20);
                const bool assembly = std::string_view(name) == "crti.o" || std::string_view(name) == "crtn.o";
                require(matchesRv64LinuxLinkInput(bytes, target_, ElfFileType::Relocatable, assembly),
                        "RV64 Linux startup ABI mismatch: " + std::string(name));
            }
        }
    } else if (target_.format == ObjectFormat::Elf) {
        std::array<char, 64> header{};
        std::ifstream startup(sdk_ / linuxStartup.front(), std::ios::binary);
        require(static_cast<bool>(startup.read(header.data(), header.size())) &&
                matchesObjectTarget(std::string_view(header.data(), header.size()), target_),
                "native link SDK crt1.o does not match " + std::string(target_.name));
    }
    if (linuxSharedRuntime_) {
        require(!details.sharedRuntimeDigest.empty(),
                "Linux shared link SDK manifest omits " + std::string(linuxSharedRuntimeName));
        checkSharedLibrary(sdk_ / linuxSharedRuntimeName, target_);
        checkSharedLibrary(sdk_ / linuxSharedLibraries.front(), target_);
        details.hasSharedProviderLibraries = files.contains(linuxNonsharedLibc) &&
            std::ranges::all_of(linuxProviderLibraries, [&](const auto* name) { return files.contains(name); });
        if (details.hasSharedProviderLibraries) {
            for (const auto* name : linuxProviderLibraries)
                checkSharedLibrary(sdk_ / name, target_);
            std::array<char, 8> magic{};
            std::ifstream archive(sdk_ / linuxNonsharedLibc, std::ios::binary);
            require(static_cast<bool>(archive.read(magic.data(), magic.size())) &&
                    std::string_view(magic.data(), magic.size()) == "!<arch>\n",
                    "Linux shared provider SDK requires a regular libc_nonshared.a archive");
        }
    } else
        details.hasLinuxMath = target_.format == ObjectFormat::Elf &&
            target_.name != "linux-i686-sse2-hosted" && files.contains("libm.a");
    if (target_.format == ObjectFormat::Coff) {
        // Old SDKs remain usable when a program does not need these imports.
        for (const auto* library : {"libws2_32.a", "libntdll.a", "libcrypt32.a", "libbcrypt.a",
                                    "libuserenv.a", "libsynchronization.a", "libbcryptprimitives.a"}) {
            if (files.contains(std::string("link/") + library))
                details.windowsSystemLibraries.emplace_back(library);
        }
    }
    return details;
}

void ApplicationLink::publish(std::string_view object, const std::function<void()>& verifySources,
                              const NativeDependencySet* dependencies,
                              const std::set<std::string>& operations,
                              const std::set<std::string>& runtimeImports) const
{
    if (dependencies) {
        if (linuxSharedRuntime_)
            require(sdkDetails_.hasSharedProviderLibraries,
                    "Linux shared native dependencies require a link SDK staged with --native-dependencies");
        dependencies->verifySources(output_);
    }

    const LinkStage stage(output_.parent_path() / (".pipelang-link-" + uniqueName()));
    const bool windows = target_.format == ObjectFormat::Coff;
    const bool mac = target_.format == ObjectFormat::MachO;
    const auto objectName = windows ? "app.obj" : "app.o";
    std::string executableName = windows ? "app.exe" : "app";
    if (mac)
        executableName = (fs::path("output") / output_.filename()).generic_string();
    const auto executable = stage.path / executableName;
    const auto objectPath = stage.path / objectName;
    atomicWrite(objectPath, object);

    std::vector<std::string> command{linker_.string()};
    const auto inputs = inputsFor(target_, linuxSharedRuntime_);
    fs::path sdkInputs = sdk_ / inputs.directory;
    if (windows) {
        const auto symbolName = symbols_.filename().string();
        const auto machine = target_.architecture == Architecture::Arm64 ? "arm64pe" : "i386pep";
        command.insert(command.end(), {"-m", machine, "-Bstatic", "--gc-sections", "--nxcompat", "--dynamicbase", "--no-insert-timestamp",
                                       "--pdb=" + symbolName, "--Xlink=/pdbaltpath:" + symbolName,
                                       "--Xlink=/pdbsourcepath:C:/pipelang-source"});
        // Relative paths keep the PDB independent of the build and SDK locations.
        fs::create_directory(stage.path / "sdk");
        for (const auto group : {inputs.startup, inputs.libraries, inputs.termination}) {
            for (const auto* name : group) {
                const auto from = sdkInputs / name;
                const auto to = stage.path / "sdk" / name;
                if (std::string_view(name) == staticRuntimeName) {
                    stageRuntime(from, to, target_);
                    continue;
                }
                std::error_code error;
                fs::create_hard_link(from, to, error);
                if (error)
                    fs::copy_file(from, to);
            }
        }
        for (const auto& library : sdkDetails_.windowsSystemLibraries)
            fs::copy_file(sdkInputs / library, stage.path / "sdk" / library);
        sdkInputs = "sdk";
    } else if (mac) {
        fs::create_directory(executable.parent_path());
        fs::create_directory(stage.path / "sdk");
        const auto archive = stage.path / "sdk" / macLibraries.front();
        stageRuntime(sdkInputs / macLibraries.front(), archive, target_);
        normalizeObjectTime(objectPath);
        normalizeObjectTime(archive);
        sdkInputs = archive.parent_path();
        const auto architecture = target_.architecture == Architecture::Arm64 ? "arm64" : "x86_64";
        command.insert(command.end(), {"-arch", architecture, "-platform_version", "macos", mac_.deploymentTarget,
                                       mac_.sdkVersion,
                                       "-syslibroot", mac_.sysroot.string(), "-oso_prefix", stage.path.string() + "/"});
    } else {
        const auto [machine, interpreter] = linuxLinkerSettings(target_);
        if (linuxSharedRuntime_) {
            fs::copy_file(sdkInputs / linuxSharedRuntimeName, stage.path / linuxSharedRuntimeName);
            command.insert(command.end(), {"-m", machine, "--dynamic-linker", interpreter,
                "--gc-sections", "--eh-frame-hdr", "--build-id=none", "-z", "noexecstack", "-z", "relro",
                "--enable-new-dtags", "-rpath", "$ORIGIN", "--export-dynamic-symbol=pipelang_native_v19_entry",
                "--allow-shlib-undefined"});
        } else {
            command.insert(command.end(), {"-m", machine, "-static", "--gc-sections", "-z", "noexecstack",
                                           "-z", "relro"});
        }
    }

    const bool mappedSignatures = (windows || mac) && (!operations.empty() || !runtimeImports.empty());
    if (mappedSignatures) {
        if (windows)
            command.push_back("--Xlink=/map:dependencies.map");
        else
            command.insert(command.end(), {"-map", "dependencies.map"});
        for (const auto& operation : operations) {
            auto marker = nativeOperationSignatureSymbol(operation);
            if (mac)
                marker.insert(0, "_");
            command.insert(command.end(), {"-u", marker});
            // Keep both symbols verified in the COFF map even if LLVM
            // eliminated the only call to the provider operation.
            if (windows)
                command.insert(command.end(), {"-u", nativeOperationSymbol(operation)});
        }
    }
    command.insert(command.end(), {"-o", executableName});
    const auto appendInputs = [&](auto group) {
        for (const auto* name : group) {
            if (target_.format == ObjectFormat::Elf && std::string_view(name) == staticRuntimeName) {
                const auto archive = stage.path / name;
                stageRuntime(sdkInputs / name, archive, target_);
                command.push_back(archive.generic_string());
            } else {
                command.push_back((sdkInputs / name).generic_string());
            }
        }
    };
    appendInputs(inputs.startup);
    if (mac) {
        command.push_back(objectPath.string());
        if (dependencies) {
            for (const auto& archive : dependencies->stage(stage.path / "dependencies")) {
                normalizeObjectTime(archive);
                command.push_back(archive.generic_string());
            }
        }
        appendInputs(inputs.libraries);
        command.insert(command.end(), {"-lc++", "-lSystem"});
        if (dependencies) {
            // The installed Rustls archives include Apple trust-store support.
            // Resolve frameworks against the selected sysroot and retain only
            // those referenced by this application.
            command.insert(command.end(), {"-dead_strip_dylibs", "-framework", "Security",
                "-framework", "CoreFoundation", "-framework", "SystemConfiguration"});
        }
    } else {
        command.push_back(objectName);
        command.push_back("--start-group");
        if (dependencies) {
            for (const auto& archive : dependencies->stage(stage.path / "dependencies")) {
                // The linker runs inside the stage. Keep its random parent out of CodeView and the PDB.
                const auto input = windows ? archive.lexically_relative(stage.path) : archive;
                command.push_back(input.generic_string());
            }
        }
        if (linuxSharedRuntime_)
            command.insert(command.end(), {"-L", ".", "-l:" + std::string(linuxSharedRuntimeName)});
        if (linuxSharedRuntime_ && dependencies) {
            command.emplace_back("--as-needed");
            appendInputs(linuxProviderLibraries);
            command.emplace_back("--no-as-needed");
        }
        appendInputs(inputs.libraries);
        if (linuxSharedRuntime_ && dependencies)
            command.push_back((sdkInputs / linuxNonsharedLibc).generic_string());
        if (sdkDetails_.hasLinuxMath)
            command.push_back((sdkInputs / "libm.a").generic_string());
        for (const auto& library : sdkDetails_.windowsSystemLibraries)
            command.push_back((sdkInputs / library).generic_string());
        command.push_back("--end-group");
    }
    appendInputs(inputs.termination);

    // A large provider can cause ld or dsymutil to repeat the same
    // diagnostic for hundreds of members. Keep the normal process bounds
    // and report a small prefix if the tool cannot finish within them.
    const auto runTool = [&](const std::vector<std::string>& arguments) {
        if (!mac || !dependencies)
            return process(arguments);

        const auto log = stage.path / "tool.log";
        try {
            return process(arguments, {}, std::chrono::seconds(45), 1U << 20, 65536, {}, log);
        } catch (const std::runtime_error& error) {
            std::ifstream stream(log, std::ios::binary);
            std::array<char, 1024> prefix{};
            stream.read(prefix.data(), prefix.size());
            const auto tool = fs::path(arguments.front()).filename().string();
            auto message = tool + ": " + error.what();
            if (stream.gcount() > 0)
                message += ": " + std::string(prefix.data(), static_cast<std::size_t>(stream.gcount()));
            throw std::runtime_error(message);
        }
    };

    const auto result = [&] {
        // This command-line driver owns the process cwd. Restore it before
        // verifying relative source paths or publishing outputs.
        const LinkDirectory directory(stage.path);
        const profiling::Span phase(profiling::Phase::Linking);
        return runTool(command);
    }();
    if (result.exit != 0) {
        auto message = "native executable link failed for " + std::string(target_.name) +
            " (exit " + std::to_string(result.exit) + ")";
        if (!result.diagnostic.empty())
            message += ": " + result.diagnostic;
        throw std::runtime_error(message);
    }
    require(result.diagnostic.empty(), "native linker reported a diagnostic: " + result.diagnostic);
    checkExecutable(executable, target_);
    if (linuxSharedRuntime_) {
        verifySharedRuntimeReference(executable, linuxSharedRuntimeName);
        if (!runtimeImports.empty())
            verifyLinkedRuntimeImports(executable, runtimeImports, stage.path / linuxSharedRuntimeName);
    } else if (!mappedSignatures && !runtimeImports.empty()) {
        verifyLinkedRuntimeImports(executable, runtimeImports);
    }
    if (mappedSignatures)
        verifyMappedSignatures(executable, stage.path / "dependencies.map", operations, windows, runtimeImports);
    else if (!operations.empty())
        verifyNativeLinkedSignatures(object, executable, operations);
    const auto dsym = stage.path / "symbols.dSYM";
    if (mac) {
        const auto symbols = profiling::measure(profiling::Phase::DebugSymbols, [&] {
            return runTool({mac_.dsymutil.string(), "--oso-prepend-path", stage.path.string(),
                            executable.string(), "--out", dsym.string()});
        });
        require(symbols.exit == 0 && symbols.diagnostic.empty(),
                "native dSYM generation failed (exit " + std::to_string(symbols.exit) + "): " + symbols.diagnostic);
        const auto dwarf = dsym / "Contents/Resources/DWARF" / output_.filename();
        regularFile(dsym / "Contents/Info.plist");
        regularFile(dwarf);
        require(fs::file_size(dwarf) <= (64U << 20), "native DWARF companion exceeds its size limit");
        std::array<char, 16> header{};
        std::ifstream stream(dwarf, std::ios::binary);
        require(static_cast<bool>(stream.read(header.data(), header.size())) &&
                matchesMachOHeader(std::string_view(header.data(), header.size()), target_,
                                   std::string_view("\x0a\0\0\0", 4)),
                "native linker did not produce a Mach-O dSYM for " + std::string(target_.name));
    }
    verifySdk();
    if (dependencies)
        dependencies->verifySources(output_);
    verifySources();
    if (windows) {
        const auto symbols = stage.path / symbols_.filename();
        regularFile(symbols);
        require(fs::file_size(symbols) <= (64U << 20), "native PDB exceeds its size limit");
        std::array<char, 32> signature{};
        std::ifstream stream(symbols, std::ios::binary);
        require(static_cast<bool>(stream.read(signature.data(), signature.size())) &&
                std::string_view(signature.data(), signature.size()) ==
                    std::string_view("Microsoft C/C++ MSF 7.00\r\n\x1a" "DS\0\0\0", 32),
                "native linker did not produce a valid PDB header");
        stream.close();
        publishWithSymbols(executable, output_, symbols, symbols_, false);
    } else if (mac) {
        publishWithSymbols(executable, output_, dsym, symbols_, true);
    } else {
        if (linuxSharedRuntime_)
            publishSharedRuntime(stage.path / linuxSharedRuntimeName, output_.parent_path() / linuxSharedRuntimeName,
                                 sdkDetails_.sharedRuntimeDigest);
        fs::rename(executable, output_);
    }
}

}
