// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "SdkCommand.hpp"
#include "CliStorage.hpp"

#include <cstdlib>
#include <iostream>

#ifdef _WIN32
#include "../support/WindowsProcessPlatform.hpp"
#else
#include <unistd.h>
#endif

namespace pipelang::cli {
using namespace tools;

namespace {
constexpr auto pinName = "pipelang.sdk.json";
constexpr auto pinSchema = "pipelang.sdk-pin.v1";
constexpr auto inventory = "sdk-release.json";
constexpr auto model = "share/pipelang-model";
constexpr std::size_t inventoryLimit = 16384;
constexpr std::size_t archiveLimit = 256U << 20;

void checkHex(const std::string& value, std::size_t length)
{
    require(value.size() == length && value.find_first_not_of("0123456789abcdef") == std::string::npos,
        "invalid SDK revision or SHA-256");
}

fs::path argumentPath(const std::string& value)
{
    return fs::path(std::u8string(value.begin(), value.end()));
}

fs::path systemTool(const std::string& name)
{
#ifdef _WIN32
    wchar_t directory[MAX_PATH + 1];
    const auto size = GetSystemDirectoryW(directory, MAX_PATH + 1);
    require(size && size <= MAX_PATH, "cannot locate Windows system tools");
    return nativeExecutable(fs::path(directory) / name);
#else
    return fs::path("/usr/bin") / name;
#endif
}

fs::path cacheDirectory(const std::string& revision)
{
    checkHex(revision, 40);
#ifdef _WIN32
    const auto* configured = _wgetenv(L"PIPELANG_SDK_CACHE");
#else
    const char* configured = std::getenv("PIPELANG_SDK_CACHE");
#endif
    const auto root = configured ? fs::path(configured) : defaultCache().parent_path() / "sdk";
    require(root.is_absolute(), "PIPELANG_SDK_CACHE must be absolute");
    const auto directory = root / revision;
    fs::create_directories(directory);
    require(!symbolicPath(directory), "unsafe SDK cache directory");
    return fs::canonical(directory);
}

void checked(const std::vector<std::string>& arguments, const std::string& operation)
{
    const auto result = process(arguments, {}, std::chrono::seconds(180));
    require(result.exit == 0, operation + " failed: " + result.diagnostic + result.output);
}

void fetch(const std::string& revision,
    const std::string& name,
    const fs::path& output,
    std::size_t limit)
{
    const char* offline = std::getenv("PIPELANG_OFFLINE");
    require(!offline || std::string_view(offline) != "1", "offline SDK cache miss: " + name);
    const auto url = "https://github.com/Dockpipe-Industries/pipelang/releases/download/sdk-dev-" +
        revision + "/" + name;
    checked({packagePath(systemTool("curl")), "--disable", "--fail", "--silent", "--show-error",
        "--location", "--proto", "=https", "--proto-redir", "=https", "--max-time", "150",
        "--max-filesize", std::to_string(limit), "--output", packagePath(output), url}, "SDK download");
    regularFile(output);
    require(fs::file_size(output) <= limit, "SDK download exceeds size limit");
}

// The native JSON codec rejects duplicate keys. The installed PipeLang client
// owns release compatibility, platform discovery and asset admission.
Json selectArchive(const std::string& revision, const std::string& bytes)
{
    const auto release = parseJson(bytes, inventoryLimit);
    const auto& platforms = release.at("sdk");
    require(platforms.is_object() && platforms.size() <= 16, "invalid SDK inventory");
    const auto client = executablePath().parent_path().parent_path() / model /
        "native-application" / nativeExecutable("pipelang-packages");
    std::vector<std::string> request{packagePath(client), "sdk-select", revision,
        text(release.at("schema"), "schema", 64), text(release.at("source_commit"), "source commit", 40)};
    for (const auto& [target, record] : platforms.items()) {
        require(!target.empty() && target.size() <= 48 &&
            target.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos,
            "invalid SDK platform");
        request.push_back(target);
        for (const auto* field : {"asset", "sha256", "manifest_sha256"})
            request.push_back(text(record.at(field), field, 96));
    }
    const auto selected = process(request);
    require(selected.exit == 0 && platforms.contains(selected.output),
        "cannot select a qualified SDK for " + revision + ": " + selected.diagnostic + selected.output);
    return platforms.at(selected.output);
}

void verify(const fs::path& prefix, const std::string& digest)
{
    const auto verifier = executablePath().parent_path() / nativeExecutable("pipelang-sdk-tool");
    checked({packagePath(verifier), "verify", "--prefix", packagePath(prefix), "--manifest",
        packagePath(prefix / model / "sdk-manifest.json"), "--sha256", digest}, "SDK verification");
}

// Publish only complete directories. Concurrent consumers verify the winner
// independently. Never unpack on top of an installed SDK.
fs::path resolve(const std::string& revision,
    const std::string& expected,
    const fs::path& cache,
    const fs::path& scratch)
{
    checkHex(expected, 64);
    const auto index = cache / inventory;
    const bool cold = !fs::exists(index);
    if (cold)
        fetch(revision, inventory, scratch / inventory, inventoryLimit);
    const auto bytes = readFile(cold ? scratch / inventory : index, inventoryLimit);
    require(sha256(bytes) == expected, "SDK inventory checksum mismatch");
    const auto record = selectArchive(revision, bytes);
    if (cold)
        atomicWrite(index, bytes);

    const auto digest = record.at("manifest_sha256").get<std::string>();
    const auto destination = cache / digest;
    if (!fs::exists(destination)) {
        const auto asset = record.at("asset").get<std::string>();
        auto archive = cache / asset;
        if (!fs::exists(archive)) {
            archive = scratch / asset;
            fetch(revision, asset, archive, archiveLimit);
        }
        regularFile(archive);
        require(fs::file_size(archive) <= archiveLimit && fileHash(archive) == record.at("sha256").get<std::string>(),
            "SDK archive checksum mismatch");
        require(!std::getenv("TAR_OPTIONS"), "unset TAR_OPTIONS before installing an SDK");
        checked({packagePath(systemTool("tar")), "-xzf", packagePath(archive), "-C", packagePath(scratch),
            "sdk"}, "SDK extraction");
        verify(scratch / "sdk", digest);
        std::error_code error;
        fs::rename(scratch / "sdk", destination, error);
        require(!error || fs::is_directory(destination), "cannot install SDK: " + error.message());
    }
    require(!symbolicPath(destination), "unsafe SDK installation directory");
    verify(destination, digest);
    return destination;
}

fs::path prepare(const fs::path& pin, const std::string& update)
{
    std::string revision = update;
    std::string digest;
    if (update.empty()) {
        const auto config = parseJson(readFile(pin, 4096), 4096);
        exactObject(config, {"schema", "revision", "release_sha256"}, {}, "SDK pin");
        require(text(config.at("schema"), "schema", 64) == pinSchema, "unsupported SDK pin schema");
        revision = text(config.at("revision"), "revision", 40);
        digest = text(config.at("release_sha256"), "release digest", 64);
        checkHex(digest, 64);
    }
    const auto cache = cacheDirectory(revision);
    const auto scratch = privateDirectory(cache, "stage-");
    try {
        if (!update.empty()) {
            fetch(revision, inventory, scratch / inventory, inventoryLimit);
            const auto bytes = readFile(scratch / inventory, inventoryLimit);
            selectArchive(revision, bytes);
            digest = sha256(bytes);
            atomicWrite(cache / inventory, bytes);
        }
        const auto prefix = resolve(revision, digest, cache, scratch);
        if (!update.empty()) {
            const Json config{{"schema", pinSchema}, {"revision", revision}, {"release_sha256", digest}};
            atomicWrite(pin, config.dump(2) + "\n");
        }
        fs::remove_all(scratch);
        return prefix;
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(scratch, ignored);
        throw;
    }
}
}

std::optional<int> dispatchSdk(int argc, char** argv)
{
    if (argc < 2)
        return std::nullopt;
    const std::string_view command(argv[1]);
    auto pin = fs::current_path() / pinName;
    if (command == "sdk") {
        std::string revision;
        if (argc == 4 && std::string_view(argv[2]) == "pin") {
            revision = argv[3];
            checkHex(revision, 40);
        } else {
            require(argc == 3 && std::string_view(argv[2]) == "resolve",
                "usage: pipelang sdk pin <dev-commit> | sdk resolve");
        }
        std::cout << packagePath(prepare(pin, revision)) << '\n';
        return 0;
    }
    if (command != "build" && command != "bindings" && command != "package")
        return std::nullopt;
    if (argc > 2) {
        Arguments arguments(argc, argv, command == "package" ? 3 : 2);
        const auto project = arguments.optional("--project-root");
        if (!project.empty())
            pin = fs::absolute(argumentPath(project)) / pinName;
    }
    if (!fs::exists(fs::symlink_status(pin)))
        return std::nullopt;

    const auto program = prepare(pin, {}) / "bin" / nativeExecutable("pipelang");
    if (fs::equivalent(program, executablePath()))
        return std::nullopt;
#ifdef _WIN32
    std::vector<std::string> invocation{packagePath(program)};
    invocation.insert(invocation.end(), argv + 1, argv + argc);
    const auto result = process(invocation, {}, std::chrono::seconds(300), 16U << 20, 1U << 20);
    std::cout << result.output;
    std::cerr << result.diagnostic;
    return result.exit;
#else
    argv[0] = const_cast<char*>(program.c_str());
    execv(program.c_str(), argv);
    throw std::runtime_error("cannot launch the pinned SDK");
#endif
}
}
