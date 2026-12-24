// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../../src/native/sdk-tools/package.hpp"
#include <array>
#include <iostream>
#include "windows_junction.hpp"

namespace {
using namespace pipelang::tools;
Json cases = Json::array();

void testHashes(const fs::path& output) {
    struct Vector {
        const char* name;
        std::string input;
        const char* digest;
    };

    std::string binary;
    for (unsigned value = 0; value < 256; ++value)
        binary.push_back(static_cast<char>(value));

    const std::array vectors{
        Vector{"empty", "", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        Vector{"55-bytes", std::string(55, 'a'), "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"},
        Vector{"56-bytes", std::string(56, 'a'), "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a"},
        Vector{"63-bytes", std::string(63, 'a'), "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34"},
        Vector{"64-bytes", std::string(64, 'a'), "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb"},
        Vector{"65-bytes", std::string(65, 'a'), "635361c48bb9eab14198e76ea8ab7f1a41685d6ad62aa9146d301d4f17eb0ae0"},
        Vector{"binary", binary, "40aff2e9d2d8922e47afd4648e6967497158785fbd1da870e7110266bf944880"},
        Vector{"million-a", std::string(1000000, 'a'), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"},
    };

    for (const auto& vector : vectors) {
        const auto path = output / "sha256" / vector.name;
        atomicWrite(path, vector.input);
        require(sha256(vector.input) == vector.digest, "SHA256 memory vector differs: " + path.string());
        require(fileHash(path) == vector.digest, "SHA256 file vector differs: " + path.string());
        cases.push_back({{"id", std::string("sha256/") + vector.name}, {"outcome", "passed"}});
    }
}

template<class Action>
void refuses(const std::string& name, Action action) {
    bool refused = false;
    try {
        action();
    } catch (const std::exception&) {
        refused = true;
    }
    require(refused, "package oracle expected refusal: " + name);
    cases.push_back({{"id", "package/" + name}, {"outcome", "refused"}});
}
void testPublicationRetries()
{
    using namespace std::chrono_literals;
    int calls = 0;
    auto waited = 0ms;
    const auto wait = [&](auto delay) { waited += delay; };
    const auto transient = [&] {
        ++calls;
        if (calls == 1)
            return std::make_error_code(std::errc::permission_denied);
        if (calls == 2)
            return std::make_error_code(std::errc::device_or_resource_busy);
        return std::error_code{};
    };
    const auto recovered = package_detail::publishWindowsDirectory(transient, wait);
    require(!recovered && calls == 3 && waited == 75ms, "publication did not recover from a temporary lock");

    calls = 0;
    waited = 0ms;
    const auto denied = std::make_error_code(std::errc::permission_denied);
    const auto locked = package_detail::publishWindowsDirectory([&] {
        ++calls;
        return denied;
    }, wait);
    require(locked == denied && calls == 6 && waited == 775ms, "publication retry limit changed");

    const auto occupied = std::make_error_code(std::errc::file_exists);
    const auto conflict = package_detail::publishWindowsDirectory([&] {
        ++calls;
        return occupied;
    }, wait);
    require(conflict == occupied && calls == 7 && waited == 775ms, "existing output was retried");
}

void denyPublication(const fs::path& stage, const fs::path& destination, std::error_code& error)
{
    require(fs::is_directory(stage), "publication missing extraction stage");
    require(!fs::exists(destination), "publication unexpectedly found an installation");
#ifdef _WIN32
    // Attribute-only handles do not participate in Windows share checks.
    // Open for data access without FILE_SHARE_DELETE for this rename.
    const auto handle = CreateFileW(stage.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    require(handle != INVALID_HANDLE_VALUE, "could not acquire publication test handle");
    fs::rename(stage, destination, error);
    require(CloseHandle(handle) != 0, "failed to release publication test handle");
#else
    // POSIX permits renaming an open directory. Inject the same denial here.
    error = std::make_error_code(std::errc::permission_denied);
#endif
}

void verifyPublicationFailure(const fs::path& manifest, const std::string& expected, const fs::path& destination)
{
    fs::path stage;
    try {
        package_detail::extractWithPublisher(manifest, expected, destination, denyPublication);
    } catch (const fs::filesystem_error& error) {
        require(error.path2() == destination && error.path1().parent_path() == destination.parent_path() &&
                error.path1().filename().string().starts_with(".pipelang-extract-"),
                "extraction failure did not identify the final rename");
        stage = error.path1();
    }
    require(!stage.empty(), "publication succeeded despite the denial");
    require(!fs::exists(stage) && !fs::exists(destination), "failed extraction left staged or published files");
}

void testExtractionRecovery(const fs::path& manifest, const fs::path& installed, const std::string& sdkHash)
{
    const auto expected = fileHash(manifest);
    const auto destination = installed.parent_path() / "retry";
    verifyPublicationFailure(manifest, expected, destination);
    verifyManifest(installed, installed / "share/sdk-manifest.json", sdkHash);

    extractSdk(manifest, expected, destination);
    verifyManifest(destination, destination / "share/sdk-manifest.json", sdkHash);
    require(fileHash(destination / "bin/tool") == fileHash(installed / "bin/tool"),
            "retried extraction changed the installed tool");
    cases.push_back({{"id", "package/recover-failed-publication"}, {"outcome", "passed"}});
}

void test(const fs::path& output) {
    const auto sdk = output / "sdk";
    atomicWrite(sdk / "bin/tool", std::string("native\0binary", 13));
    fs::permissions(sdk / "bin/tool", fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read | fs::perms::others_exec);
    atomicWrite(sdk / "include/empty.hpp", "");
    atomicWrite(sdk / "share/license", "fixture license\n");
    const auto sdkManifest = sdk / "share/sdk-manifest.json";
    recordManifest(sdk, sdkManifest, Json::array({"bin", "include", "share"}));
    const auto sdkHash = fileHash(sdkManifest);
    const auto first = output / "first";
    const auto second = output / "second";
    packageSdk(sdk, sdkManifest, sdkHash, first);
    packageSdk(sdk, sdkManifest, sdkHash, second);
    const auto archive = first / "pipelang-native-sdk.tar";
    const auto manifest = first / "sdk-package.json";
    require(fileHash(archive) == fileHash(second / archive.filename()) && fileHash(manifest) == fileHash(second / manifest.filename()), "native SDK packages are not deterministic");
    const auto original = readFile(archive, 1U << 20);
    const auto metadata = parseJson(readFile(manifest, 1U << 20));
    const auto installed = output / "installed";
    extractSdk(manifest, fileHash(manifest), installed);
    verifyManifest(installed, installed / "share/sdk-manifest.json", sdkHash);
    require(readFile(installed / "bin/tool", 128) == std::string("native\0binary", 13) && fs::file_size(installed / "include/empty.hpp") == 0, "package round trip changed binary/empty files");
    require((fs::status(installed / "bin/tool").permissions() & fs::perms::owner_exec) != fs::perms::none, "package lost executable mode");
    cases.push_back({{"id", "package/deterministic-round-trip"}, {"outcome", "passed"}});
    refuses("existing-extraction-output", [&] { extractSdk(manifest, fileHash(manifest), installed); });
    testExtractionRecovery(manifest, installed, sdkHash);
    require(readFile(installed / "bin/tool", 128) == std::string("native\0binary", 13), "refused extraction changed existing output");
    refuses("existing-package-output", [&] { packageSdk(sdk, sdkManifest, sdkHash, first); });
    refuses("wrong-metadata-pin", [&] { extractSdk(manifest, std::string(64, '0'), output / "wrong-pin"); });
    const auto badManifest = first / "bad-package.json";
    const auto changed = [&](const std::string& name, const Json& value) {
        atomicWrite(badManifest, canonical(value));
        refuses(name, [&] { extractSdk(badManifest, fileHash(badManifest), output / ("refused-" + name)); });
        require(!fs::exists(output / ("refused-" + name)), "refused extraction published output");
    };
    auto bad = metadata;
    bad["files"].push_back(bad["files"].front());
    changed("duplicate-member", bad);
    bad = metadata;
    bad["files"][0]["path"] = "../escape";
    changed("path-traversal", bad);
    bad = metadata;
    bad["files"][0]["mode"] = 04755;
    changed("special-permissions", bad);
    bad = metadata;
    bad["files"][0]["bytes"] = (64U << 20) + 1;
    changed("member-capacity", bad);
    bad = metadata;
    bad["files"][0]["sha256"] = std::string(64, '0');
    changed("member-checksum", bad);
    bad = metadata;
    bad["target"] = "unqualified/target";
    changed("target-identity", bad);
    bad = metadata;
    bad["format"] = "zip";
    changed("archive-format", bad);
    bad = metadata;
    bad["archive"]["bytes"] = (128U << 20) + 1;
    changed("archive-capacity", bad);
    bad = metadata;
    bad["archive"]["sha256"] = std::string(64, '0');
    changed("archive-checksum", bad);
    auto damaged = original;
    damaged[0] = damaged[0] == 'x' ? 'y' : 'x';
    atomicWrite(archive, damaged);
    bad = metadata;
    bad["archive"]["sha256"] = sha256(damaged);
    changed("header-checksum", bad);
    atomicWrite(archive, original + std::string(512, '\0'));
    bad = metadata;
    bad["archive"]["bytes"] = original.size() + 512;
    bad["archive"]["sha256"] = fileHash(archive);
    changed("trailing-data", bad);
    atomicWrite(archive, original);
#ifdef _WIN32
    const auto junctionTarget = output / "junction-target";
    atomicWrite(junctionTarget / "protected", "outside package roots");
    pipelang::tests::DirectoryJunction junction(sdk / "bin/alias", junctionTarget);
#else
    fs::create_symlink(sdk / "bin/tool", sdk / "bin/alias");
#endif
    refuses("symbolic-input", [&] { packageSdk(sdk, sdkManifest, sdkHash, output / "symbolic"); });
#ifdef _WIN32
    junction.remove();
    require(readFile(junctionTarget / "protected", 128) == "outside package roots", "junction fixture changed its target");
#else
    fs::remove(sdk / "bin/alias");
#endif
    refuses("output-within-sdk", [&] { packageSdk(sdk, sdkManifest, sdkHash, sdk / "package"); });
    atomicWrite(sdk / "bin/tool", "altered SDK executable");
    refuses("altered-sdk", [&] { packageSdk(sdk, sdkManifest, sdkHash, output / "altered"); });
    atomicWrite(output / "acceptance.json", canonical({{"status", "passed"}, {"cases", cases},
        {"archive_format", "deterministic-ustar"}, {"native_package_round_trip", true}}));
}
}
int main(int argc, char** argv) {
    using namespace pipelang::tools;
    try {
        if (argc == 5 && std::string_view(argv[1]) == "--deny-publication") {
            verifyPublicationFailure(argv[2], argv[3], argv[4]);
            std::cout << "Final SDK rename refused and staging retired before retry\n";
            return 0;
        }
        require(argc == 2, "package tests require a fresh absolute proof directory");
        const fs::path output = argv[1];
        require(output.is_absolute() && !fs::exists(output), "package proof must be fresh and absolute");
        fs::create_directories(output);
        testPublicationRetries();
        testHashes(output);
        test(output);
        std::cout << cases.size() << " C++ package cases passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "package oracle: " << error.what() << '\n';
        return 1;
    }
}
