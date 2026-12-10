// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CompilerProfileTests.hpp"
#include "../../src/native/support/support.hpp"

#include <cstdlib>
#include <set>

namespace {
using namespace pipelang::tools;

ProcessResult compile(const fs::path& modelCompiler, const std::string& request, const fs::path& receiptDirectory)
{
#ifdef _WIN32
    // Scope the environment to this child launch, including when process throws.
    struct ProfileEnvironment {
        std::wstring previous;
        explicit ProfileEnvironment(const fs::path& directory)
        {
            if (const auto* value = _wgetenv(L"PIPELANG_COMPILER_PROFILE_DIR"))
                previous = value;
            require(_wputenv_s(L"PIPELANG_COMPILER_PROFILE_DIR", directory.c_str()) == 0,
                    "cannot select compiler profile directory");
        }
        ~ProfileEnvironment() { _wputenv_s(L"PIPELANG_COMPILER_PROFILE_DIR", previous.c_str()); }
    } environment(receiptDirectory);
    return process({modelCompiler.string()}, request);
#else
    return process({"/usr/bin/env", "PIPELANG_COMPILER_PROFILE_DIR=" + receiptDirectory.string(),
                    modelCompiler.string()}, request);
#endif
}

#ifdef __linux__
void verifyPublicationFailure(const fs::path& compiler, const std::string& request)
{
    const auto baseline = compile(compiler, request, {});
    // procfs admits the directory handle but refuses creation, including for root.
    const auto measured = compile(compiler, request, "/proc/self/fd");
    const auto expectedDiagnostic = baseline.diagnostic +
        "pipelang-modelc: profile receipt publication failed after the command returned exit code " +
        std::to_string(baseline.exit) + ". Any command output already written is retained.";
    require(measured.exit == 2 && measured.output == baseline.output &&
            measured.diagnostic.starts_with(expectedDiagnostic),
            "receipt publication failure lost the completed compiler outcome");
}
#endif

void compare(const fs::path& modelCompiler, const fs::path& directory, const std::string& request,
             const std::string& outcome, const std::set<std::string>& requiredPhases)
{
    require(fs::create_directories(directory), "profile contract requires a fresh directory");
    const auto baseline = compile(modelCompiler, request, {});
    require(fs::is_empty(directory), "disabled instrumentation wrote a receipt");
    const auto measured = compile(modelCompiler, request, directory);
    require(measured.exit == baseline.exit && measured.output == baseline.output &&
            measured.diagnostic == baseline.diagnostic, "instrumentation changed the compiler result");

    auto files = fs::directory_iterator(directory);
    const auto end = fs::directory_iterator();
    require(files != end && files->path().extension() == ".json", "compiler did not produce a JSON receipt");
#ifdef _WIN32
    require(windowsPrivateFile(files->path()), "compiler profile receipt grants access outside its owner");
#else
    const auto otherPermissions = fs::perms::group_all | fs::perms::others_all;
    require((files->status().permissions() & otherPermissions) == fs::perms::none,
        "compiler profile receipt grants access outside its owner");
#endif
    const auto receipt = parseJson(readFile(files->path(), 16384));
    require(++files == end, "compiler wrote more than one receipt");
    require(receipt.at("schema") == "pipelang.compiler-phases.v1" && receipt.at("tool") == "pipelang-modelc" &&
            receipt.at("exit_code") == baseline.exit && receipt.at("outcome") == outcome,
            "profile receipt identity or outcome differs");
    require(receipt.at("peak_memory_bytes").is_number_unsigned() && receipt.at("peak_memory_bytes") > 0,
            "compiler did not measure process peak memory");
    std::set<std::string> names;
    std::uint64_t selfTotal = 0;
    for (const auto& phase : receipt.at("phases")) {
        require(phase.at("calls") > 0 && phase.at("kind") == "driver" &&
                names.insert(phase.at("name").get<std::string>()).second, "invalid model compiler phase");
        const auto self = phase.at("self_ns").get<std::uint64_t>();
        const auto inclusive = phase.at("wall_ns").get<std::uint64_t>();
        require(self <= inclusive, "phase self time exceeds inclusive time");
        if (phase.at("name") == "binding")
            require(self < inclusive, "module binding must exclude nested parsing from its self time");
        selfTotal += self;
    }
    require(selfTotal <= receipt.at("wall_ns").get<std::uint64_t>(), "nested phase durations were double counted");
    for (const auto& name : requiredPhases)
        require(names.contains(name), "missing compiler phase: " + name);
}
}

void compilerProfileContracts(const std::filesystem::path& sdk, const std::filesystem::path& output)
{
    const auto compiler = nativeExecutable(sdk / "bin/pipelang-modelc");
    const Json project{{"protocol", "pipelang.native-model-analysis.v1"}, {"entry", "App"},
        {"modules", Json::array({{{"name", "App"}, {"path", "App.pipe"},
                                 {"source", "module App; public Record Data { public int value; }"}}})}};
    compare(compiler, output / "success", project.dump(), "success",
            {"startup", "input_verification", "parsing", "binding", "type_checking"});
    auto invalid = project;
    invalid["modules"][0]["source"] = "module App; public Record Data {";
    compare(compiler, output / "diagnostic", invalid.dump(), "diagnostic", {"parsing", "binding"});
    compare(compiler, output / "failure", "{", "failure", {"input_verification"});
#ifdef __linux__
    verifyPublicationFailure(compiler, project.dump());
    verifyPublicationFailure(compiler, "{");
#endif
}
