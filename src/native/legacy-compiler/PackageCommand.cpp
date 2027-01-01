// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "PackageCommand.hpp"
#include "CliStorage.hpp"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>

#ifdef _WIN32
#include <sddl.h>
#else
#include <fcntl.h>
#include <limits.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace pipelang::cli {
using namespace tools;

std::string packagePath(const fs::path& path)
{
    const auto bytes = path.generic_u8string();
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

namespace {
// Existing ancestors can have multiple spellings on case-insensitive hosts.
// Resolve identity before allowing an origin to contain private registry data.
bool containsDirectory(const fs::path& parent, fs::path child)
{
    if (!fs::exists(parent))
        return false;

    while (!child.empty()) {
        if (fs::exists(child) && fs::equivalent(parent, child))
            return true;
        if (child == child.root_path())
            break;
        child = child.parent_path();
    }
    return false;
}

void physicalDirectory(const fs::path& directory)
{
    auto path = directory.root_path();
    for (const auto& component : directory.relative_path()) {
        if (component.empty() || component == ".")
            continue;
        require(component != "..", "package directory contains traversal");
        path /= component;
        require(fs::is_directory(fs::symlink_status(path)), "expected a physical directory: " + path.string());
#ifdef _WIN32
        const auto attributes = GetFileAttributesW(path.c_str());
        require(attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT),
            "package directory is a reparse point: " + path.string());
#endif
    }
}

}

fs::path privateDirectory(const fs::path& parent, const std::string& prefix)
{
#ifdef _WIN32
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    require(ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:P(A;OICI;FA;;;OW)", SDDL_REVISION_1, &descriptor, nullptr),
        "cannot initialize private directory permissions");
    const std::unique_ptr<void, decltype(&LocalFree)> owner(descriptor, LocalFree);
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    const auto path = parent / (prefix + uniqueName());
    require(CreateDirectoryW(path.c_str(), &attributes), "cannot reserve private build directory");
    return path;
#else
    auto path = (parent / (prefix + "XXXXXX")).string();
    require(mkdtemp(path.data()) != nullptr, "cannot reserve private build directory");
    return path;
#endif
}

fs::path defaultCache()
{
#ifdef _WIN32
    const auto* local = _wgetenv(L"LOCALAPPDATA");
    require(local && fs::path(local).is_absolute(), "select --cache or set an absolute LOCALAPPDATA");
    return fs::path(local) / "pipelang/packages";
#else
    const char* cache = std::getenv("XDG_CACHE_HOME");
    if (cache && fs::path(cache).is_absolute())
        return fs::path(cache) / "pipelang/packages";

    const char* home = std::getenv("HOME");
    require(home && fs::path(home).is_absolute(), "select --cache or set an absolute HOME");
    return fs::path(home) / ".cache/pipelang/packages";
#endif
}

namespace {
// Allow a bounded multi-library graph without changing ordinary application limits.
ProcessResult runPackageEngine(std::vector<std::string> command)
{
#ifdef _WIN32
    if (!std::getenv("PIPELANG_APPLICATION_STEPS"))
        require(_putenv_s("PIPELANG_APPLICATION_STEPS", "33554432") == 0, "cannot configure package budget");
#else
    if (!std::getenv("PIPELANG_APPLICATION_STEPS"))
        command.insert(command.begin(), {"/usr/bin/env", "PIPELANG_APPLICATION_STEPS=33554432"});
#endif
    return process(command, {}, std::chrono::seconds(120));
}

// Newly written files can briefly be open without delete sharing. Keep the
// project lease and retry only the same move, never replacing a destination.
void moveRestore(const fs::path& source, const fs::path& destination)
{
#ifdef _WIN32
    for (unsigned attempt = 0; ; ++attempt) {
        if (MoveFileW(source.c_str(), destination.c_str()))
            return;

        const auto error = GetLastError();
        if (attempt == 20 || (error != ERROR_ACCESS_DENIED &&
                error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION)) {
            throw fs::filesystem_error("cannot move local restore", source, destination,
                std::error_code(static_cast<int>(error), std::system_category()));
        }

        Sleep(50);
    }
#else
    fs::rename(source, destination);
#endif
}

#ifdef _WIN32
// A directory rename cannot replace a populated directory on Windows. Recover
// either side of an interrupted publication while holding the project lease.
void recoverRestore(const fs::path& directory)
{
    const auto previous = directory / "previous";
    if (!fs::exists(fs::symlink_status(previous)))
        return;

    physicalDirectory(previous);
    regularFile(previous / "install.receipt.json");
    const auto current = directory / "restore";
    if (!fs::exists(fs::symlink_status(current))) {
        moveRestore(previous, current);
        return;
    }

    physicalDirectory(current);
    regularFile(current / "install.receipt.json");
    fs::remove_all(previous);
}
#endif

// Local restores share the project lease. Only a complete snapshot may replace
// the prior one, and the compiler always sees the stable directory name.
void publishRestore(const fs::path& pending)
{
    const auto current = pending.parent_path() / "restore";
    if (!fs::exists(fs::symlink_status(current))) {
        moveRestore(pending, current);
        return;
    }

    physicalDirectory(current);
    regularFile(current / "install.receipt.json");
#ifdef _WIN32
    const auto previous = pending.parent_path() / "previous";
    moveRestore(current, previous);
    try {
        moveRestore(pending, current);
    } catch (const fs::filesystem_error&) {
        moveRestore(previous, current);
        throw;
    }

    fs::remove_all(previous);
#elif defined(__APPLE__)
    require(renamex_np(pending.c_str(), current.c_str(), RENAME_SWAP) == 0,
        "cannot exchange local restore directories");
#else
    require(renameat2(AT_FDCWD, pending.c_str(), AT_FDCWD, current.c_str(), RENAME_EXCHANGE) == 0,
        "cannot exchange local restore directories");
#endif
}

#ifdef _WIN32
// Create the cache privately from the first open. Keep a non-delete-sharing
// directory handle as well as the cooperating writers' exclusive file lease.
void openCache(const fs::path& directory, windows_process::Handle& handle)
{
    require(directory.has_filename(), "expected a dedicated package cache directory");
    const auto parent = directory.parent_path();
    fs::create_directories(parent);
    physicalDirectory(parent);

    PSECURITY_DESCRIPTOR descriptor = nullptr;
    require(ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:P(A;OICI;FA;;;OW)", SDDL_REVISION_1, &descriptor, nullptr),
        "cannot initialize private package cache permissions");
    const std::unique_ptr<void, decltype(&LocalFree)> owner(descriptor, LocalFree);
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    require(CreateDirectoryW(directory.c_str(), &attributes) || GetLastError() == ERROR_ALREADY_EXISTS,
        "cannot create private package cache");

    *handle.address() = CreateFileW(directory.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    require(handle.get() != INVALID_HANDLE_VALUE && GetFileInformationByHandle(handle.get(), &info) &&
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT),
        "expected a physical package cache");
}

void lease(const fs::path& directory, windows_process::Handle& handle)
{
    physicalDirectory(directory);
    // Open a stable, non-inheritable lease with no sharing. Never truncate
    // an existing file or follow a junction at the lease path.
    const auto path = directory / ".pipelang-lease";
    *handle.address() = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
        OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT | FILE_ATTRIBUTE_HIDDEN, nullptr);
    BY_HANDLE_FILE_INFORMATION metadata{};
    require(handle.get() != INVALID_HANDLE_VALUE && GetFileInformationByHandle(handle.get(), &metadata) &&
        !(metadata.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
        metadata.nNumberOfLinks == 1, "package directory is busy or unsafe: " + directory.string());
}
#else
int lease(const fs::path& directory)
{
    // Each directory is selected independently by the caller. Lock the same
    // directory that was validated, even when a parent is a symlink.
    auto selected = directory;
    if (!selected.has_filename())
        selected = selected.parent_path();

    struct stat expected {};
    require(lstat(selected.c_str(), &expected) == 0 && S_ISDIR(expected.st_mode),
        "expected a package directory, not a symlink: " + directory.string());

    char resolved[PATH_MAX];
    require(realpath(selected.c_str(), resolved) != nullptr,
        "cannot resolve package directory " + directory.string());
    const int descriptor = open(resolved, O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_RDONLY);
    require(descriptor >= 0, "cannot open package directory " + directory.string());

    struct stat opened {};
    if (fstat(descriptor, &opened) != 0 || opened.st_dev != expected.st_dev || opened.st_ino != expected.st_ino) {
        close(descriptor);
        throw std::runtime_error("package directory changed: " + directory.string());
    }
    if (flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
        close(descriptor);
        throw std::runtime_error("package directory is busy: " + directory.string());
    }
    return descriptor;
}
#endif

bool usesPublisherEffects(const fs::path& project)
{
    // Signing regenerates the row from the author manifest. Promotion
    // consumes the existing release metadata. Check both inputs.
    const auto uses = [&](const char* name, const char* protocol) {
        const auto input = project / name;
        if (!fs::exists(input))
            return false;
        regularFile(input);
        const auto document = parseJson(readFile(input, 65536), 65536);
        return document.at("protocol") == protocol;
    };
    return uses("pipelang.json", "pipelang.packages.v2") ||
           uses("release.json", "pipelang.release-metadata.v2");
}

// The compiler checks the restored graph. Also verify the physical files
// beside the reviewed row, which may differ from a previously filled cache.
void checkReleaseFiles(const fs::path& project, const std::string& row)
{
    std::istringstream fields(row);
    std::string identity, publisher, sdk, descriptor, dependencies, inventory, metadata, extra;
    require((fields >> identity >> publisher >> sdk >> descriptor >> dependencies >> inventory >> metadata) &&
            !(fields >> extra), "expected one release row with publisher metadata");
    const auto document = readFile(project / "release.json", 65536);
    const auto library = readFile(project / "library.json", 65536);
    require(sha256(document) == metadata && sha256(library) == descriptor,
            "published metadata or descriptor differs from reviewed release");
    const auto sources = parseJson(library, 65536).at("sources");
    require(sources.is_array() && !sources.empty() && sources.size() <= 128, "invalid release source inventory");
    const auto root = project / "src";
    physicalDirectory(root);
    std::set<std::string> expected;
    for (const auto& item : sources) {
        const auto name = text(item.at("path"), "release source", 4096);
        portablePath(name);
        require(expected.insert(name).second, "duplicate release source");
        for (auto parent = fs::path(name).parent_path(); !parent.empty(); parent = parent.parent_path())
            expected.insert(parent.generic_string());
    }
    for (const auto& item : fs::recursive_directory_iterator(root)) {
        const auto name = item.path().lexically_relative(root).generic_string();
        require(!symbolicPath(item.path()) && expected.erase(name) == 1,
                "unexpected release source entry: " + name);
    }
    require(expected.empty(), "missing release source entry");
    for (const auto& item : sources) {
        const auto name = item.at("path").get<std::string>();
        const auto path = root / name;
        physicalDirectory(path.parent_path());
        const auto& digest = item.at("sha256");
        require(digest.is_string() && sha256(readFile(path, 1U << 20)) == digest.get_ref<const std::string&>(),
                "release source changed since packing: " + name);
    }
}

// Select only a digest-bound provider. A release cannot supply an absolute
// path or cause a search through host libraries during an offline replay.
fs::path qualificationProvider(const fs::path& manifest, const fs::path& cache, const std::string& digest)
{
    require(digest.size() == 64 && digest.find_first_not_of("0123456789abcdef") == std::string::npos,
            "invalid qualification provider digest");
    const auto installed = manifest.parent_path() / "native-application" / "platform.json";
    if (fs::exists(installed)) {
        regularFile(installed);
        if (sha256(readFile(installed, 65536)) == digest)
            return installed;
    }

    const auto directory = cache / "native" / digest;
    const auto provider = directory / "native.json";
    require(fs::exists(provider), "qualification provider unavailable offline: " + digest);
    physicalDirectory(directory);
    regularFile(provider);
    require(sha256(readFile(provider, 65536)) == digest, "qualification provider digest mismatch");
    return provider;
}

// Tools and paths are explicit operator inputs. Never execute a command
// supplied by release metadata or by a qualification document.
std::string replayQualification(const fs::path& project, const fs::path& manifest,
                                const fs::path& scratch, Arguments& arguments)
{
    const auto absolute = [&](const std::string& option) {
        const fs::path path(arguments.take(option));
        require(path.is_absolute(), option + " requires an absolute path");
        return path;
    };
    const auto lock = absolute("--qualification-lock");
    const auto pin = arguments.take("--qualification-lock-sha256");
    regularFile(lock);
    const auto bytes = readFile(lock, 1U << 20);
    require(sha256(bytes) == pin, "release qualification lock digest mismatch");
    const auto binding = parseJson(bytes);
    require(binding.at("protocol") == "pipelang.package-release-qualification.v1",
            "expected a release qualification lock");
    const auto& qualification = binding.at("qualification");
    const auto release = project / "release";
    regularFile(release);
    const auto row = readFile(release, 65536);
    const auto releasePin = sha256(row);
    require(qualification.at("release_sha256") == releasePin, "qualification does not cover this release");
    checkReleaseFiles(project, row);

    const auto consumer = absolute("--qualification-project");
    require(!fs::equivalent(consumer, project), "qualification requires a separate consumer");
    const auto description = absolute("--qualification-target");
    regularFile(description);
    const auto targetBytes = readFile(description, 65536);
    const auto targetPin = sha256(targetBytes);
    require(binding.at("target_description_sha256") == targetPin, "qualification target digest mismatch");
    const auto target = parseJson(targetBytes, 65536);
    const auto link = absolute("--qualification-link-sdk");
    const auto linkPin = text(target.at("environment").at("sysroot").at("link_sdk_sha256"), "link SDK", 64);
    const auto sdk = manifest.parent_path().parent_path().parent_path();
    const auto sdkPin = fileHash(manifest);
    // Replay can cross-link a different executable format than the host uses.
    auto output = scratch / "qualified";
    if (target.at("machine").at("object_format") == "coff")
        output.replace_extension(".exe");

    const auto cache = absolute("--qualification-cache");
    std::vector<std::string> command{
        packagePath(executablePath()), "build", "--offline",
        "--project-root", packagePath(consumer), "--project-entry", arguments.take("--qualification-source"),
        "--entry", text(qualification.at("entry"), "qualification entry", 4096),
        "--cache", packagePath(cache),
        "--target", text(target.at("id"), "target", 128),
        "--target-description", packagePath(description), "--target-description-sha256", targetPin,
        "--sdk-prefix", packagePath(sdk), "--sdk-manifest", packagePath(manifest),
        "--sdk-manifest-sha256", sdkPin, "--link-sdk", packagePath(link), "--link-sdk-sha256", linkPin,
        "--llc", packagePath(absolute("--qualification-llc")),
        "--linker", packagePath(absolute("--qualification-linker")),
        "--package-release", packagePath(release), "--package-release-sha256", releasePin,
        "--require-package-effects-coverage", "--package-target-lock", packagePath(lock),
        "--package-target-lock-sha256", pin, "--output", packagePath(output)
    };
    if (binding.value("process_entry", false))
        command.push_back("--process-entry");
    const auto& environment = target.at("environment");
    if (environment.at("name") == "macos") {
        const auto version = text(environment.at("sysroot").at("macos_sdk_version"), "macOS SDK version", 64);
        const auto floor = text(environment.at("deployment_floor"), "macOS deployment target", 64);
        command.insert(command.end(), {
            "--macos-sdk-version", version, "--macos-deployment-target", floor,
            "--macos-sysroot", packagePath(absolute("--qualification-macos-sysroot")),
            "--dsymutil", packagePath(absolute("--qualification-dsymutil"))
        });
    }
    const auto& provider = binding.at("native_dependencies_sha256");
    if (!provider.is_null()) {
        const auto digest = text(provider, "qualification provider digest", 64);
        const auto selected = qualificationProvider(manifest, cache, digest);
        command.insert(command.end(), {"--native-dependencies", packagePath(selected),
                                       "--native-dependencies-sha256", digest});
    }
    const auto result = process(command, {}, std::chrono::seconds(120));
    require(result.exit == 0, "release qualification failed: " + result.diagnostic);
    regularFile(output);
    require(fs::file_size(output) > 0 && fileHash(release) == releasePin && fileHash(lock) == pin &&
            fileHash(description) == targetPin && fileHash(manifest) == sdkPin,
            "release qualification inputs changed during replay");
    checkReleaseFiles(project, row);
    return releasePin;
}
}

PackageSession::~PackageSession()
{
    if (!pendingRestore.empty()) {
        std::error_code ignored;
        fs::remove_all(pendingRestore, ignored);
    }
    if (!linkDirectory.empty()) {
        std::error_code ignored;
        fs::remove_all(linkDirectory, ignored);
    }
#ifndef _WIN32
    if (cacheLease >= 0)
        close(cacheLease);
    if (projectLease >= 0)
        close(projectLease);
#endif
}

int PackageSession::command(int argc, char** argv)
{
    if (argc == 2 || (argc == 3 && std::string_view(argv[2]) == "--help")) {
        std::cout << "pipelang package capabilities  Report installed operations and prerequisites as JSON.\n"
                     "pipelang package init NAME --author NAME --license ID --repository HTTPS_URL\n"
                     "  [--version VERSION] [--description TEXT] [--homepage URL] [--registry ID]\n"
                     "pipelang package describe  Refresh the current SDK source library descriptor.\n"
                     "pipelang package bind-host  Bind the reviewed lock to this installed SDK.\n"
                     "pipelang package add NAME[@VERSION] [--publisher OWNER] [--registry ID] [--bind-host]\n"
                     "pipelang package pack --publisher OWNER  Prepare an unsigned release locally.\n"
                     "pipelang package verify-release [--print-qualified-release]  Replay a v2 release qualification offline.\n"
                     "  v2 sign, publish and verify-release require --qualification-lock FILE\n"
                     "  --qualification-lock-sha256 HASH --qualification-project DIR --qualification-source FILE\n"
                     "  --qualification-target FILE --qualification-link-sdk DIR --qualification-cache DIR\n"
                     "  --qualification-llc FILE --qualification-linker FILE\n"
                     "  macOS also requires --qualification-macos-sysroot DIR --qualification-dsymutil FILE\n"
                     "pipelang package sign --publisher OWNER --key FILE\n"
                     "pipelang package init-registry --admin NEW_DIR --registry ID\n"
                     "pipelang package authorize --admin DIR --registry ID --name NAME --publisher OWNER --public-key FILE\n"
                     "pipelang package publish --admin DIR --registry ID --primary DIR --mirror DIR --identity NAME@VERSION [--mode publish|stage|withdraw]\n"
                     "pipelang package upload --admin DIR --registry ID --origin DIR --account ID --previous SHA256|- --profile FILE [--bucket NAME]\n"
                     "pipelang package update\n"
                     "pipelang package install [--offline] [--cache DIR] [--local]\n"
                     "  --local explicitly selects pipelang.local.json for this install only.\n"
                     "  --project-root DIR defaults to the current directory.\n"
                     "  pipelang.json declares exact versions. Review and commit pipelang.lock.json.\n"
                     "  --origin DIR selects a local registry instead of HTTPS.\n"
                     "  Configure REGISTRY.pem and REGISTRY.floor for custom registries.\n"
                     "  Project builds restore pipelang.lock.json automatically.\n";
        return 0;
    }
    const std::string operation = argv[2];
    Arguments arguments(argc, argv, 3);
    local = arguments.flag("--local");
    require(!local || operation == "install", "--local is only allowed for install or managed build");

    if (operation == "capabilities") {
        arguments.finish();
        const auto model = executablePath().parent_path().parent_path() / "share/pipelang-model";
        const auto engine = nativeExecutable(model / "native-application/pipelang-packages");
        regularFile(engine);
        const auto result = runPackageEngine({packagePath(engine), operation, packagePath(model / "sdk-manifest.json")});
        std::cout << result.output;
        std::cerr << result.diagnostic;
        return result.exit;
    }

    const auto project = fs::canonical(arguments.optional("--project-root", "."));
    return run(operation, project, arguments, false);
}

int PackageSession::restore(Arguments& arguments, std::vector<std::string>& invocation, bool checkedScalar)
{
    const fs::path root = arguments.optional("--project-root");
    local = arguments.flag("--local");
    applicationManifest = arguments.optional("--stage");
    require(!checkedScalar || applicationManifest.empty(), "--stage requires an executable build");
    require(!local || applicationManifest.empty(), "--local cannot be used with --stage");
    require(!local || (!root.empty() && fs::is_regular_file(root / "pipelang.json")),
        "--local requires a package-managed --project-root");
    if (!applicationManifest.empty()) {
        require(!root.empty() && fs::is_regular_file(root / "pipelang.lock.json"),
            "--stage requires a locked project");
        applicationProject = fs::absolute(root);
        physicalDirectory(applicationProject);
        // Validate the caller's path before removing harmless dot components.
        applicationProject = fs::canonical(applicationProject);
        require(arguments.optional("--pdb").empty(), "--stage owns the private debug symbol path");
        applicationOutput = fs::absolute(arguments.take("--output"));
        require(applicationOutput.has_filename(), "--stage requires a new output directory");

        // The compiler can publish more than one file. Keep them private until
        // the installed PipeLang tool admits the complete asset inventory.
        linkDirectory = privateDirectory(fs::canonical(fs::temp_directory_path()), "pipelang-application.");
        invocation.insert(invocation.end(), {"--output", packagePath(nativeExecutable(linkDirectory / "program"))});
    }
    if (root.empty())
        return 0;
    const auto& compilerRoot = applicationProject.empty() ? root : applicationProject;
    invocation.insert(invocation.end(), {"--project-root", compilerRoot.string()});
    if (!fs::exists(fs::symlink_status(root / "pipelang.json")) &&
        !fs::exists(fs::symlink_status(root / "pipelang.lock.json")))
        return 0;

    const auto project = fs::canonical(root);
    require(fs::exists(project / "pipelang.json"), "pipelang.lock.json requires pipelang.json");
    require(arguments.optional("--source-libraries").empty(),
        "a package-managed build cannot override --source-libraries");
    auto references = project / ".pipelang/references.json";
    if (local) {
        const auto directory = project / ".pipelang/local/bin";
        const auto output = fs::absolute(arguments.take("--output")).lexically_normal();
        require(output.parent_path() == directory && output.has_filename(),
            "--local requires --output " + directory.string() + "/NAME");
        require(arguments.optional("--pdb").empty(), "--local does not support a separate --pdb output");
        invocation.insert(invocation.end(), {"--output", output.string()});
        references = project / ".pipelang/local/restore/references.json";
    }

    const int status = run("install", project, arguments, true);
    if (status == 0)
        invocation.insert(invocation.end(), {"--source-libraries", references.string()});
    return status;
}

int PackageSession::publishApplication() const
{
    if (linkDirectory.empty())
        return 0;

    const auto model = executablePath().parent_path().parent_path() / "share/pipelang-model";
    const auto engine = nativeExecutable(model / "native-application/pipelang-packages");
    regularFile(engine);
    const auto result = runPackageEngine({packagePath(engine), "stage", packagePath(applicationProject),
        applicationManifest, packagePath(linkDirectory), packagePath(applicationOutput.parent_path()),
        packagePath(applicationOutput.filename())});
    std::cout << result.output;
    std::cerr << result.diagnostic;
    return result.exit;
}

int PackageSession::run(const std::string& operation,
    const fs::path& project,
    Arguments& arguments,
    bool building)
{
    const auto model = executablePath().parent_path().parent_path() / "share/pipelang-model";
    const auto engine = nativeExecutable(model / "native-application/pipelang-packages");
    require(fs::is_regular_file(engine), "package management requires an SDK with pipelang-packages");
    regularFile(engine);
    for (const auto* name : {"pipelang.json", "pipelang.lock.json", "pipelang.host.json"}) {
        const auto path = project / name;
        require(!fs::is_symlink(path), "package inputs cannot be symlinks: " + path.string());
        if (fs::exists(path))
            regularFile(path);
    }
    const auto manifest = model / "sdk-manifest.json";
    regularFile(manifest);

    if (operation != "install" && operation != "update" && operation != "pack" &&
        operation != "add" && operation != "init" && operation != "describe" && operation != "bind-host") {
        const auto input = arguments.optional("--admin");
        std::string admin = "-";
        auto operatorRoot = project;
        fs::path adminDirectory;
        if (!input.empty()) {
            const auto selected = fs::absolute(input);
            if (operation == "init-registry" || operation == "authorize" ||
                operation == "publish" || operation == "upload") {
                require(selected.has_filename() && selected.filename() != "." && selected.filename() != "..",
                    "select a dedicated registry directory");
                adminDirectory = fs::canonical(selected.parent_path()) / selected.filename();
                admin = packagePath(adminDirectory);
                if (operation == "init-registry") {
                    operatorRoot = adminDirectory.parent_path();
                } else {
#ifdef _WIN32
                    lease(adminDirectory, cacheLease);
#else
                    cacheLease = lease(adminDirectory);
#endif
                }
            } else {
                const auto path = fs::weakly_canonical(selected);
                adminDirectory = path;
                admin = packagePath(path);
#ifdef __linux__
                cacheLease = lease(path);
#endif
            }
        }
        std::vector<std::string> command{packagePath(engine), "operator", operation, packagePath(operatorRoot),
            packagePath(manifest), admin, arguments.optional("--registry", "-")};
        const bool verify = operation == "verify-release";
        const auto mode = operation == "publish" ? arguments.optional("--mode") : std::string{};
        if (!mode.empty())
            command.insert(command.end(), {"--mode", mode});
        if (verify) {
            // The operator holds the writer lease while requesting this read-only
            // replay. The returned digest must match the row it will consume.
            linkDirectory = privateDirectory(fs::canonical(fs::temp_directory_path()), "pipelang-release.");
            const bool printDigest = arguments.flag("--print-qualified-release");
            const auto releasePin = replayQualification(project, manifest, linkDirectory, arguments);
            arguments.finish();
            if (printDigest)
                std::cout << releasePin;
            else
                std::cout << "Verified package release qualification.\n";
            return 0;
        }
        if (operation == "sign" || operation == "publish") {
#ifdef _WIN32
            lease(project, projectLease);
#else
            projectLease = lease(project);
#endif
            if (mode != "withdraw" && usesPublisherEffects(project)) {
                for (const auto* flag : {"--qualification-lock", "--qualification-lock-sha256",
                         "--qualification-project", "--qualification-source", "--qualification-cache",
                         "--qualification-target", "--qualification-link-sdk", "--qualification-llc",
                         "--qualification-linker"}) {
                    command.push_back(flag);
                    command.push_back(arguments.take(flag));
                }
                const auto sysroot = arguments.optional("--qualification-macos-sysroot");
                const auto dsymutil = arguments.optional("--qualification-dsymutil");
                if (!sysroot.empty() || !dsymutil.empty()) {
                    require(fs::path(sysroot).is_absolute() && fs::path(dsymutil).is_absolute(),
                            "macOS qualification requires absolute sysroot and dsymutil paths");
                    command.insert(command.end(), {"--qualification-macos-sysroot", sysroot,
                                                   "--qualification-dsymutil", dsymutil});
                }
            }
        }
        const auto options = arguments.rest();
        for (std::size_t index = 0; index < options.size(); index += 2) {
            require(index + 1 < options.size(), "expected a value for " + options[index]);
            const auto& flag = options[index];
            const auto& value = options[index + 1];
            command.push_back(flag);
            if (flag == "--primary" || flag == "--mirror" || flag == "--origin" ||
                flag == "--key" || flag == "--public-key" || flag == "--profile") {
                require(!value.empty(), "missing path for " + flag);
                const auto path = fs::weakly_canonical(fs::absolute(value));
                if (flag == "--primary" || flag == "--mirror" || flag == "--origin") {
                    require(!adminDirectory.empty() && fs::is_directory(adminDirectory) &&
                        !containsDirectory(adminDirectory, path) && !containsDirectory(path, adminDirectory),
                        "private admin directory must be outside the public registry");
                } else {
                    regularFile(path);
                }
                command.push_back(packagePath(path));
            } else {
                command.push_back(value);
            }
        }
        if (operation == "sign" || operation == "publish") {
            const auto state = project / ".pipelang";
            fs::create_directory(state);
            physicalDirectory(state);
        }
        const auto result = runPackageEngine(std::move(command));
        std::cout << result.output;
        std::cerr << result.diagnostic;
        return result.exit;
    }

    const bool offline = arguments.flag("--offline");
    const auto origin = arguments.optional("--origin");
    require(!offline || (origin.empty() && operation == "install"),
        "--offline requires install or build without --origin");
    std::string source = "public-https";
    if (offline)
        source = "-";
    else if (!origin.empty())
        source = packagePath(fs::canonical(origin));

    std::string registry = "-";
    std::string identity = "-";
    std::string publisher = "-";
    std::vector<std::string> metadata;
    if (operation == "init") {
        registry = arguments.optional("--registry", "pipelang-production");
        const auto repository = arguments.take("--repository");
        metadata = {arguments.take("--author"), arguments.take("--license"), repository,
            arguments.optional("--homepage", repository), arguments.optional("--description")};
        const auto version = arguments.optional("--version", "0.1.0");
        const auto names = arguments.rest();
        require(names.size() == 1, "expected one library name");
        identity = names.front() + "@" + version;
    } else if (operation == "pack") {
        require(origin.empty(), "pack does not use a registry origin");
        publisher = arguments.take("--publisher");
    } else if (operation == "add") {
        registry = arguments.optional("--registry", "-");
        publisher = arguments.optional("--publisher", "-");
        if (arguments.flag("--bind-host"))
            metadata.emplace_back("bind-host");
        const auto positional = arguments.rest();
        require(positional.size() == 1, "expected one package NAME or NAME@VERSION");
        identity = positional.front();
    }

    fs::path cache = project;
    if (operation == "install") {
        const auto selected = arguments.optional("--cache");
        cache = selected.empty() ? defaultCache() : fs::absolute(selected).lexically_normal();
    }
    if (!building)
        arguments.finish();

#ifdef _WIN32
    lease(project, projectLease);
#else
    projectLease = lease(project);
#endif
    const auto state = project / ".pipelang";
    fs::create_directory(state);
    require(!fs::is_symlink(state), "package state must be a project directory");
#ifdef _WIN32
    physicalDirectory(state);
#endif
    if (operation == "install") {
        const auto directory = state / "local";
        if (local) {
            for (const auto& path : {directory, directory / "bin"}) {
                fs::create_directory(path);
                physicalDirectory(path);
            }
#ifdef _WIN32
            recoverRestore(directory);
#endif
        }

        // Compare existing ancestors by file identity so drive letters and
        // case-insensitive aliases cannot redirect the cache into local state.
        auto ancestor = fs::weakly_canonical(cache);
        const auto relative = ancestor.lexically_relative(directory);
        require(ancestor != state && (relative.empty() || *relative.begin() == ".."),
            "package cache cannot overlap local development state");
        if (fs::exists(directory)) {
            while (ancestor.has_relative_path()) {
                require(!fs::exists(ancestor) || !fs::equivalent(ancestor, directory),
                    "package cache cannot overlap local development state");
                ancestor = ancestor.parent_path();
            }
        }
#ifdef _WIN32
        openCache(cache, cacheDirectory);
#else
        if (fs::create_directories(cache))
            fs::permissions(cache, fs::perms::owner_all);
#endif
        require(fs::canonical(cache) != project, "choose a separate package cache directory");
#ifdef _WIN32
        lease(cache, cacheLease);
#else
        cacheLease = lease(cache);
#endif
    }
    std::vector<std::string> command{packagePath(engine), operation, packagePath(project), packagePath(manifest),
        packagePath(cache), source, registry, identity, publisher};
    command.insert(command.end(), metadata.begin(), metadata.end());
#ifdef __linux__
    if (operation == "install") {
        // Address the parent-held lease across exec and every nested tool. The
        // persistent compiler references must still use the user's cache path.
        command.push_back("/proc/" + std::to_string(getpid()) + "/fd/" + std::to_string(cacheLease));
    }
#else
    if (local)
        command.push_back(packagePath(cache));
#endif
    if (local) {
        pendingRestore = privateDirectory(state / "local", "pending.");
        command.push_back(packagePath(pendingRestore.filename()));
    }

    const auto result = runPackageEngine(std::move(command));
#ifndef _WIN32
    if (operation == "install") {
        struct stat leased {};
        struct stat selected {};
        require(fstat(cacheLease, &leased) == 0 && stat(cache.c_str(), &selected) == 0 &&
                leased.st_dev == selected.st_dev && leased.st_ino == selected.st_ino,
            "package cache directory changed during install");
    }
#endif
    if (local && result.exit == 0) {
        publishRestore(pendingRestore);
        std::cerr << "Local development packages active for this command. See "
                  << packagePath(state / "local/restore/install.receipt.json") << '\n';
    }
    std::cout << result.output;
    std::cerr << result.diagnostic;
    return result.exit;
}

}
