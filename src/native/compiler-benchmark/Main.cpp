// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Trial.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <tuple>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/utsname.h>
#endif

namespace pipelang::benchmark {
namespace {
using tools::require;
using Command = std::vector<std::string>;

#ifdef _WIN32
constexpr auto executableSuffix = ".exe";
constexpr auto objectSuffix = ".obj";
constexpr auto operatingSystem = "windows";
#elif defined(__APPLE__)
constexpr auto executableSuffix = "";
constexpr auto objectSuffix = ".o";
constexpr auto operatingSystem = "macos";
#else
constexpr auto executableSuffix = "";
constexpr auto objectSuffix = ".o";
constexpr auto operatingSystem = "linux";
#endif

const std::vector<Fixture> fixtures = {
    {"small", 16, false}, {"chain-256", 256, false}, {"chain-1000", 1000, false}, {"multi-file", 16, true}
};

struct Config {
    fs::path output;
    fs::path sdk;
    fs::path runner;
    fs::path model;
    fs::path object;
    fs::path pipe;
    fs::path llc;
    fs::path linker;
    fs::path linkSdk;
    std::string linkDigest;
    fs::path macosSysroot;
    std::string macosSdkVersion;
    std::string macosDeploymentTarget;
    fs::path dsymutil;
    std::map<Language, fs::path> comparisons;
    unsigned samples = 3;
    unsigned warmups = 1;
    unsigned timeout = 90;
    bool phases = true;
    bool linuxSharedRuntime = false;
    Json receipt;
};

struct Recipe {
    std::string phase;
    std::string profile;
    std::string cache;
    std::string coverage;
    fs::path artifact;
    Command command;
    std::string unavailable;
};

std::string hostArchitecture() {
#if defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    return "x86-64";
#else
    return "unknown";
#endif
}

Json hostIdentity() {
#ifdef _WIN32
    char buffer[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD length = sizeof(buffer);
    Json identity = Json::object();
    if (::GetComputerNameA(buffer, &length))
        identity["name"] = std::string(buffer, length);
    if (const auto shell = std::getenv("ComSpec")) {
        const auto version = tools::process({shell, "/d", "/c", "ver"}, {}, std::chrono::seconds(5));
        if (version.exit == 0)
            identity["os_release"] = normalizeNewline(version.output);
    }
#else
    struct utsname data {};
    Json identity = Json::object();
    if (::uname(&data) == 0) {
        identity["name"] = data.nodename;
        identity["os_release"] = data.release;
        identity["machine"] = data.machine;
    }
#endif
    const auto image = std::getenv("ImageOS");
    const auto version = std::getenv("ImageVersion");
    if (image)
        identity["runner_image"] = image;
    if (version)
        identity["runner_image_version"] = version;
    return identity;
}

fs::path absoluteFile(const std::string& value) {
    const fs::path path(value);
    require(path.is_absolute() && fs::is_regular_file(path), "select an absolute regular file: " + value);
    return path.lexically_normal();
}

fs::path optionalFile(const std::string& value) {
    return value.empty() ? fs::path{} : absoluteFile(value);
}

fs::path absoluteDirectory(const std::string& value) {
    const fs::path path(value);
    require(path.is_absolute() && fs::is_directory(path), "select an absolute existing directory: " + value);
    return fs::canonical(path);
}

unsigned boundedNumber(const std::string& input, unsigned minimum, unsigned maximum) {
    std::size_t used = 0;
    const auto value = std::stoul(input, &used);
    require(used == input.size() && value >= minimum && value <= maximum, "benchmark setting is out of range");
    return static_cast<unsigned>(value);
}

Json describeTool(const fs::path& path, std::string versionFlag, const std::string& expectedDigest = {}) {
    const auto digest = tools::fileHash(fs::canonical(path));
    require(expectedDigest.empty() || expectedDigest == digest, "tool checksum mismatch: " + path.string());
    const auto version = tools::process({path.string(), std::move(versionFlag)}, {}, std::chrono::seconds(5));
    return {{"path", path.string()}, {"sha256", digest}, {"version", version.output + version.diagnostic},
            {"version_exit", version.exit}};
}

Config parseOptions(int argc, char** argv) {
    tools::Arguments arguments(argc, argv);
    Config config;
    config.sdk = absoluteDirectory(arguments.take("--sdk"));
    config.runner = absoluteFile(arguments.take("--runner"));
    const fs::path output = arguments.take("--output");
    require(output.is_absolute() && !fs::exists(fs::symlink_status(output)), "select a fresh absolute output directory");
    config.output = fs::canonical(output.parent_path()) / output.filename();
    config.samples = boundedNumber(arguments.optional("--samples", "3"), 1, 9);
    config.warmups = boundedNumber(arguments.optional("--warmups", "1"), 0, 3);
    config.timeout = boundedNumber(arguments.optional("--timeout", "90"), 1, 240);
    config.phases = !arguments.flag("--no-phases");
    config.linuxSharedRuntime = arguments.flag("--linux-shared-runtime");
    config.model = absoluteFile((config.sdk / "bin" / (std::string("pipelang-modelc") + executableSuffix)).string());
    config.pipe = absoluteFile((config.sdk / "bin" / (std::string("pipelang") + executableSuffix)).string());
    config.object = config.sdk / "share/pipelang-model/native-application" /
        (std::string("pipelang-objectc") + executableSuffix);
    config.llc = optionalFile(arguments.optional("--llc"));
    config.linker = optionalFile(arguments.optional("--linker"));
    config.linkDigest = arguments.optional("--link-sdk-sha256");
    const std::string linkSdk = arguments.optional("--link-sdk");
    if (!linkSdk.empty())
        config.linkSdk = absoluteDirectory(linkSdk);
    if (!config.linker.empty() || !config.linkSdk.empty() || !config.linkDigest.empty()) {
        require(!config.llc.empty() && !config.linker.empty() && !config.linkSdk.empty() && !config.linkDigest.empty(),
            "native executable trials require --llc, --linker, --link-sdk and --link-sdk-sha256");
        require(tools::fileHash(config.linkSdk / "link-sdk.json") == config.linkDigest,
            "link SDK descriptor checksum differs");
    }
    if (config.linuxSharedRuntime)
        require(std::string_view(operatingSystem) == "linux" && !config.linker.empty(),
            "--linux-shared-runtime requires a Linux native linker and link SDK");
    const auto sysroot = arguments.optional("--macos-sysroot");
    if (!sysroot.empty())
        config.macosSysroot = absoluteDirectory(sysroot);
    config.macosSdkVersion = arguments.optional("--macos-sdk-version");
    config.macosDeploymentTarget = arguments.optional("--macos-deployment-target");
    config.dsymutil = optionalFile(arguments.optional("--dsymutil"));
    if (std::string_view(operatingSystem) == "macos" && !config.linker.empty())
        require(!config.macosSysroot.empty() && !config.macosSdkVersion.empty() && !config.dsymutil.empty(),
            "macOS executable trials require --macos-sysroot, --macos-sdk-version and --dsymutil");

    const auto manifest = config.sdk / "share/pipelang-model/sdk-manifest.json";
    auto sdk = inventory(config.sdk);
    sdk["root"] = config.sdk.string();
    sdk["manifest_sha256"] = tools::fileHash(manifest);
    sdk["archive"] = nullptr;
    const auto archive = optionalFile(arguments.optional("--sdk-archive"));
    if (!archive.empty())
        sdk["archive"] = {{"path", archive.string()}, {"bytes", fs::file_size(archive)},
                           {"sha256", tools::fileHash(archive)}};

    Json toolchains{{"pipelang", describeTool(config.pipe, "--version")},
                    {"pipelang_model", {{"path", config.model.string()}, {"sha256", tools::fileHash(config.model)}}},
                    {"containment", {{"path", config.runner.string()}, {"sha256", tools::fileHash(config.runner)}}}};
    if (fs::is_regular_file(config.object))
        toolchains["pipelang_object"] =
            {{"path", config.object.string()}, {"sha256", tools::fileHash(config.object)}};
    if (!config.llc.empty())
        toolchains["llc"] = describeTool(config.llc, "--version");
    if (!config.linker.empty()) {
        toolchains["linker"] = describeTool(config.linker,
            std::string_view(operatingSystem) == "macos" ? "-v" : "--version");
        toolchains["link_sdk"] = {{"path", config.linkSdk.string()}, {"manifest_sha256", config.linkDigest}};
    }
    if (!config.dsymutil.empty())
        toolchains["dsymutil"] = describeTool(config.dsymutil, "--version");

    for (const auto& [language, option, versionFlag] : {
        std::tuple{Language::go, "--go", "version"}, std::tuple{Language::rust, "--rustc", "--version"},
        std::tuple{Language::cxx, "--cxx", "--version"}}) {
        const auto path = optionalFile(arguments.optional(option));
        const auto digest = arguments.optional(std::string(option) + "-sha256");
        require(path.empty() == digest.empty(), std::string(option) + " and its SHA-256 must be supplied together");
        if (path.empty())
            continue;
        config.comparisons[language] = path;
        toolchains[languageName(language)] = describeTool(path, versionFlag, digest);
    }
    config.receipt = {{"schema", "pipelang.compiler-benchmark.v1"},
        {"revision", arguments.take("--revision")}, {"runner_class", arguments.take("--runner-class")},
        {"os", operatingSystem}, {"architecture", hostArchitecture()}, {"host", hostIdentity()},
        {"warmup_count", config.warmups}, {"sample_count", config.samples},
        {"compiler_timeout_s", config.timeout}, {"containment_timeout_s", config.timeout + 10},
        {"sdk", std::move(sdk)}, {"toolchains", std::move(toolchains)}, {"workloads", Json::array()}};
    arguments.finish();
    return config;
}

Command pipeNative(const Config& config, const Fixture& fixture, const fs::path& source,
                   std::string_view profile, const fs::path& output, bool executable) {
    Command command;
    if (executable)
        command = {config.pipe.string(), "build", "--linker", config.linker.string(),
                   "--link-sdk", config.linkSdk.string(), "--link-sdk-sha256", config.linkDigest};
    else
        command = {config.object.string(), "--runtime"};
    if (executable && config.linuxSharedRuntime)
        command.emplace_back("--linux-shared-runtime");
    if (executable && !config.macosSysroot.empty()) {
        command.insert(command.end(), {"--macos-sysroot", config.macosSysroot.string(), "--macos-sdk-version",
            config.macosSdkVersion, "--dsymutil", config.dsymutil.string()});
        if (!config.macosDeploymentTarget.empty())
            command.insert(command.end(), {"--macos-deployment-target", config.macosDeploymentTarget});
    }
    if (executable && std::string_view(operatingSystem) == "windows")
        command.insert(command.end(), {"--pdb", (output.parent_path() / "app.pdb").string()});
    if (fixture.multipleFiles)
        command.insert(command.end(), {"--project-root", source.parent_path().string(), "--project-entry", "Entry.pipe"});
    else
        command.insert(command.end(), {"--source", (source / "Entry.pipe").string()});
    command.insert(command.end(), {"--entry", "Probe.App.Run", "--llc", config.llc.string(),
        "--profile", std::string(profile), "--output", output.string()});
    return command;
}

Command externalCommand(const Config& config, Language language, const Fixture& fixture,
                        const Recipe& recipe) {
    Command command{config.comparisons.at(language).string()};
    const bool release = recipe.profile == "release";
    const bool linux = std::string_view(operatingSystem) == "linux";
    const bool executable = recipe.phase == "executable";
    if (language == Language::go) {
        command.insert(command.end(), {"build", "-p=2", "-trimpath", "-buildvcs=false"});
        if (recipe.phase == "dependencies") {
            command.insert(command.end(), {"fmt", "os", "strconv"});
            return command;
        }
        command.insert(command.end(), {"-o", recipe.artifact.string()});
        if (release)
            command.emplace_back("-ldflags=-s -w");
        else
            command.emplace_back("-gcflags=all=-N -l");
        command.emplace_back(".");
    } else if (language == Language::rust) {
        if (executable && linux)
            command.insert(command.end(), {"-C", "target-feature=+crt-static"});
        if (recipe.phase == "check")
            command.insert(command.end(), {"--emit=metadata", "--crate-type=lib", "-A", "dead_code"});
        if (recipe.phase == "object")
            command.emplace_back("--emit=obj");
        if (recipe.phase != "check") {
            command.insert(command.end(), {"-C", release ? "opt-level=2" : "opt-level=0",
                "-C", release ? "debuginfo=line-tables-only" : "debuginfo=2"});
        }
        command.insert(command.end(), {"main.rs", "-o", recipe.artifact.string()});
    } else {
        command.emplace_back("-std=c++20");
        if (recipe.phase == "check")
            command.emplace_back("-fsyntax-only");
        else
            command.insert(command.end(), {release ? "-O2" : "-O0", release ? "-g0" : "-g"});
        if (recipe.phase == "object")
            command.emplace_back("-c");
        if (executable && linux)
            command.emplace_back("-static");
        command.emplace_back("main.cpp");
        if (fixture.multipleFiles)
            command.emplace_back("helper.cpp");
        if (!recipe.artifact.empty())
            command.insert(command.end(), {"-o", recipe.artifact.string()});
    }
    return command;
}

std::vector<Recipe> recipes(const Config& config, Language language, const Fixture& fixture,
                            const fs::path& source) {
    const auto build = source.parent_path() / "build";
    const auto app = build / "executable" / (std::string("app") + executableSuffix);
    const auto object = build / "object" / (std::string("app") + objectSuffix);
    const auto metadata = build / "check" / "app.rmeta";
    std::vector<Recipe> result;
    if (language == Language::pipe) {
        result.push_back({"check", "analysis", "fresh-process", "parse and analyze, JSON analysis response",
            {}, {config.model.string()}, {}});
        if (fixture.id == "small" && config.phases)
            result.push_back({"check", "analysis-uninstrumented", "fresh-process",
                "same JSON analysis request with phase recording disabled", {}, {config.model.string()}, {}});
        const bool hasObject = !config.llc.empty() && fs::is_regular_file(config.object);
        result.push_back({"object", "release", "fresh-build", "host relocatable object from the native backend", object,
            hasObject ? pipeNative(config, fixture, source, "release", object, false) : Command{},
            hasObject ? "" : "pinned LLVM object emission unavailable on this lane"});
        const bool hasLinker = hasObject && !config.linker.empty();
        const auto releaseProfile = config.linuxSharedRuntime ? "release-shared" : "release";
        const auto releaseCoverage = config.linuxSharedRuntime
            ? "native compile and link with the shared runtime, including both deployed files"
            : "native compile and link, default release debug outputs";
        result.push_back({"executable", releaseProfile, "fresh-build", releaseCoverage, app,
            hasLinker ? pipeNative(config, fixture, source, "release", app, true) : Command{},
            hasLinker ? "" : "pinned native linker and link SDK unavailable on this lane"});
        if (fixture.multipleFiles && !config.comparisons.empty()) {
            auto repeat = result.back();
            repeat.cache = "warm-no-op";
            result.push_back(repeat);
            repeat.cache = "one-file-edit";
            result.push_back(std::move(repeat));
        }
        if (!config.comparisons.empty() && (fixture.id == "small" || fixture.multipleFiles)) {
            const auto debug = build / "debug" / (std::string("app") + executableSuffix);
            const auto debugProfile = config.linuxSharedRuntime ? "debug-shared" : "debug";
            result.push_back({"executable", debugProfile, "fresh-build", "native debug compile and link", debug,
                hasLinker ? pipeNative(config, fixture, source, "debug", debug, true) : Command{},
                hasLinker ? "" : "pinned native linker and link SDK unavailable on this lane"});
        }
        return result;
    }

    if (language == Language::go) {
        result.push_back({"check", "analysis", "fresh-process", "check-only unavailable", {}, {},
            "normal Go build emits a package archive or executable"});
        result.push_back({"object", "release", "fresh-build", "object-only unavailable", {}, {},
            "the normal Go build driver does not publish a standalone relocatable object"});
        result.push_back({"executable", "release", "empty-build-cache",
            "build application and standard-library dependencies from empty Go build cache, symbols and DWARF stripped",
            app, {}, {}});
        result.push_back({"dependencies", "release", "prime-build-cache",
            "prime separate empty Go cache by compiling the application's standard-library dependencies",
            {}, {}, {}});
        result.push_back({"executable", "release", "fresh-app-warm-dependencies",
            "fresh application build and link with primed standard-library dependencies, symbols and DWARF stripped",
            app, {}, {}});
    } else if (language == Language::rust) {
        result.push_back({"check", "analysis", "fresh-process", "rustc metadata emission", metadata, {}, {}});
        result.push_back({"object", "release", "fresh-build", "rustc optimization and object emission", object, {}, {}});
        result.push_back({"executable", "release", "fresh-build", "rustc compile and link, line-tables only", app, {}, {}});
    } else {
        result.push_back({"check", "analysis", "fresh-process", "C++ language and header checking", {}, {}, {}});
        result.push_back({"object", "release", "fresh-build", "C++ compile to one relocatable object", object, {},
            fixture.multipleFiles ? "multi-file C++ object emission produces multiple separate objects" : ""});
        result.push_back({"executable", "release", "fresh-build", "direct C++ compile and link without debug info", app, {}, {}});
    }
    if (fixture.multipleFiles) {
        auto repeat = result.back();
        repeat.cache = "warm-no-op";
        result.push_back(repeat);
        repeat.cache = "one-file-edit";
        result.push_back(std::move(repeat));
    }
    if (fixture.id == "small" || fixture.multipleFiles) {
        const auto debug = build / "debug" / (std::string("app") + executableSuffix);
        result.push_back({"executable", "debug", language == Language::go ? "empty-build-cache" : "fresh-build",
            "unoptimized compile and link with debug info", debug, {}, {}});
    }
    for (auto& recipe : result) {
        if (recipe.unavailable.empty())
            recipe.command = externalCommand(config, language, fixture, recipe);
    }
    return result;
}

void record(Config& config, const Fixture& fixture, Language language, const Recipe& recipe,
            Json result) {
    auto& workloads = config.receipt["workloads"];
    const auto name = languageName(language);
    const auto key = std::tuple(fixture.id, name, recipe.phase, recipe.profile, recipe.cache);
    const auto existing = std::find_if(workloads.begin(), workloads.end(), [&](const auto& entry) {
        return key == std::tuple(entry.at("id").template get<std::string>(),
            entry.at("language").template get<std::string>(), entry.at("phase").template get<std::string>(),
            entry.at("profile").template get<std::string>(), entry.at("cache").template get<std::string>());
    });
    if (existing != workloads.end()) {
        if (!result.is_null())
            existing->at("samples").push_back(std::move(result));
        return;
    }
    Json entry{{"id", fixture.id}, {"language", name}, {"phase", recipe.phase},
        {"profile", recipe.profile}, {"cache", recipe.cache}, {"coverage", recipe.coverage},
        {"locals", fixture.locals}, {"multiple_files", fixture.multipleFiles},
        {"samples", Json::array()}};
    if (recipe.unavailable.empty())
        entry["status"] = "pending";
    else {
        entry["status"] = "unavailable";
        entry["reason"] = recipe.unavailable;
    }
    if (!result.is_null())
        entry["samples"].push_back(std::move(result));
    workloads.push_back(std::move(entry));
}

std::map<std::string, std::string> environmentFor(Language language, const fs::path& root,
                                                const fs::path& cache) {
    const auto temporary = (root / "tmp").string();
    std::map<std::string, std::string> environment{
        {"TMPDIR", temporary}, {"TMP", temporary}, {"TEMP", temporary}, {"PIPELANG_COMPILER_PROFILE_DIR", ""}};
    if (language == Language::go) {
        environment.insert({{"CGO_ENABLED", "0"}, {"GOPATH", (root / "gopath").string()},
            {"GOCACHE", cache.string()}, {"GOTMPDIR", temporary},
            {"GOMAXPROCS", "2"}, {"GOENV", "off"}, {"GOWORK", "off"}, {"GO111MODULE", "off"},
            {"GOTOOLCHAIN", "local"}, {"GOFLAGS", ""}, {"GOPROXY", "off"}, {"GOSUMDB", "off"},
            {"GOOS", ""}, {"GOARCH", ""}, {"GOEXPERIMENT", ""}, {"GOAMD64", ""}, {"GOARM64", ""}});
    }
    return environment;
}

void runFixture(Config& config, const Fixture& fixture, Language language, unsigned round) {
    const bool warmup = round < config.warmups;
    const auto root = config.output / (fixture.id + "-" + languageName(language) + "-" + std::to_string(round));
    const auto source = root / "src";
    fs::create_directories(source);
    fs::create_directory(root / "tmp");
    writeFixture(fixture, language, source, false);
    const auto fixtureBytes = inventory(source).at("total_bytes");
    bool edited = false;
    bool cleanBuildSucceeded = false;
    bool primeSucceeded = false;
    for (const auto& recipe : recipes(config, language, fixture, source)) {
        if (!recipe.unavailable.empty()) {
            record(config, fixture, language, recipe, nullptr);
            continue;
        }
        Json result;
        const auto directory = root / (recipe.phase + "-" + recipe.profile + "-" + recipe.cache);
        const bool pipe = language == Language::pipe;
        const bool go = language == Language::go;
        const bool analyze = pipe && recipe.phase == "check";
        const bool profile = config.phases && pipe && recipe.profile != "analysis-uninstrumented";
        const bool update = recipe.cache == "one-file-edit";
        const bool reuse = update || recipe.cache == "warm-no-op";
        const bool warmDependencies = recipe.cache == "fresh-app-warm-dependencies";
        const bool prime = recipe.phase == "dependencies";
        const bool executable = recipe.phase == "executable";
        const auto cache = root / (prime || warmDependencies || (go && reuse) ? "cache-warm" : "cache");
        const auto profileCache = recipe.profile.starts_with("debug") ? root / "cache-debug" : cache;
        auto environment = environmentFor(language, root, profileCache);
        if (edited != update) {
            writeFixture(fixture, language, source, update);
            edited = update;
        }
        if (warmDependencies && !primeSucceeded) {
            cleanBuildSucceeded = false;
            result = {{"outcome", "not-run"}, {"error", "Go dependency cache setup did not succeed"},
                      {"wall_ns", nullptr}};
        } else if (reuse && !cleanBuildSucceeded) {
            result = {{"outcome", "not-run"}, {"error", "fresh executable build did not succeed"},
                      {"wall_ns", nullptr}};
        } else {
            if (!recipe.artifact.empty()) {
                fs::create_directories(recipe.artifact.parent_path());
                // The output is part of the normal warm build path. The oracle will
                // reject a stale executable when the edited input changes its result.
                if (!reuse) {
                    fs::remove(recipe.artifact);
                    if (executable && language == Language::pipe && config.linuxSharedRuntime)
                        fs::remove(recipe.artifact.parent_path() / "libpipelang_native_app_runtime.so.19");
                }
            }
            if (profile) {
                const auto phasePath = directory / "phases";
                fs::create_directories(phasePath);
                environment["PIPELANG_COMPILER_PROFILE_DIR"] = phasePath.string();
            }
            Trial trial{directory, source, analyze ? root / "analysis.json" : fs::path{},
                recipe.artifact, executable ? recipe.artifact : fs::path{}, profileCache, std::move(environment),
                recipe.command, {}, config.timeout, analyze};
            if (executable) {
                for (const int input : {1, -3})
                    trial.expectedValues.emplace_back(input, expectedValue(fixture, input, edited));
            }
            result = measure(config.runner, trial);
            if (profile && result.at("outcome") == "success" && fs::is_empty(directory / "phases")) {
                result["outcome"] = "failed";
                result["error"] = "instrumented compiler produced no phase receipts";
            }
            if (prime)
                primeSucceeded = result.at("outcome") == "success";
            if (executable && recipe.profile.starts_with("release") && !reuse)
                cleanBuildSucceeded = result.at("outcome") == "success";
            if (go && recipe.cache == "empty-build-cache")
                fs::remove_all(profileCache);
        }
        result["fixture_source_bytes"] = fixtureBytes;
        result["warmup"] = warmup;
        result["round"] = round;
        record(config, fixture, language, recipe, std::move(result));
    }
    // The cache is measured before removal. Durable evidence holds the original
    // commands, sources and runnable build outputs without duplicating Go's cache.
    fs::remove_all(root / "cache-warm");
    fs::remove_all(root / "gopath");
}

bool summarize(Config& config) {
    bool completed = true;
    for (auto& workload : config.receipt.at("workloads")) {
        if (workload.at("status") == "unavailable")
            continue;
        std::vector<std::uint64_t> values;
        unsigned unsuccessful = 0;
        for (const auto& sample : workload.at("samples")) {
            if (sample.at("outcome") != "success") {
                ++unsuccessful;
                continue;
            }
            if (!sample.at("warmup").template get<bool>())
                values.push_back(sample.at("wall_ns").template get<std::uint64_t>());
        }
        const bool available = unsuccessful == 0 && values.size() == config.samples;
        workload["status"] = available ? "completed" : "incomplete";
        workload["unsuccessful_count"] = unsuccessful;
        workload["measured_count"] = values.size();
        workload["summary"] = nullptr;
        if (!available) {
            completed = false;
            continue;
        }
        std::sort(values.begin(), values.end());
        const auto lastLowerHalf = values[(values.size() - 1) / 2];
        const auto firstUpperHalf = values[values.size() / 2];
        workload["summary"] = {{"median_wall_ns", lastLowerHalf + (firstUpperHalf - lastLowerHalf) / 2},
                               {"min_wall_ns", values.front()}, {"max_wall_ns", values.back()}};
    }
    config.receipt["status"] = completed ? "completed" : "incomplete";
    return completed;
}
}
}

int main(int argc, char** argv) {
    using namespace pipelang::benchmark;
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--run-command")
            return runCommand(argv[2]);
        if (argc == 3 && std::string_view(argv[1]) == "--reserve-output") {
            const fs::path output(argv[2]);
            require(output.is_absolute() && output.has_filename(), "select a fresh absolute benchmark output");
            fs::create_directories(output.parent_path());
            require(fs::create_directory(output), "cannot reserve fresh benchmark output: " + output.string());
            return 0;
        }
        auto config = parseOptions(argc, argv);
        require(fs::create_directory(config.output), "cannot create fresh benchmark output");
        // Interleave languages on the same host to reduce systematic order effects.
        std::vector<Language> languages{Language::pipe};
        for (const auto& [language, path] : config.comparisons) {
            static_cast<void>(path);
            languages.push_back(language);
        }
        std::string runError;
        try {
            for (unsigned round = 0; round < config.warmups + config.samples; ++round) {
                for (const auto& fixture : fixtures) {
                    for (std::size_t index = 0; index < languages.size(); ++index)
                        runFixture(config, fixture, languages[(index + round) % languages.size()], round);
                }
            }
        } catch (const std::exception& error) {
            runError = error.what();
        }
        const bool accepted = summarize(config) && runError.empty();
        if (!runError.empty()) {
            config.receipt["status"] = "incomplete";
            config.receipt["error"] = runError;
            std::cerr << "pipelang-compiler-benchmark: " << runError << '\n';
        }
        pipelang::tools::atomicWrite(config.output / "receipt.json", pipelang::tools::canonical(config.receipt));
        std::cout << "Compiler benchmark receipt: " << config.output / "receipt.json" << '\n';
        return accepted ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << "pipelang-compiler-benchmark: " << error.what() << '\n';
        return 2;
    }
}
