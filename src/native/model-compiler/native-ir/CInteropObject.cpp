// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../../support/profiling/CompilerProfile.hpp"
#include "CInteropObject.hpp"

#include "../CInteropCompiler.hpp"
#include "../../support/support.hpp"
#include "Target.hpp"

namespace pipelang::models::native_ir {
namespace {

namespace fs = std::filesystem;

class ObjectStage {
public:
    explicit ObjectStage(const fs::path& output)
        : path_(fs::absolute(output).parent_path() / (".pipelang-c-" + tools::uniqueName()))
    {
        fs::create_directories(path_.parent_path());
        tools::require(fs::create_directory(path_), "cannot reserve C interop object staging directory");
    }

    ObjectStage(const ObjectStage&) = delete;
    ObjectStage& operator=(const ObjectStage&) = delete;

    ~ObjectStage()
    {
        std::error_code error;
        fs::remove(path_ / "interop.o", error);
        fs::remove(path_, error);
    }

    fs::path object() const { return path_ / "interop.o"; }

private:
    fs::path path_;
};

}

std::string compileCInteropObject(const std::string& source,
    std::string_view entry,
    std::string_view symbol,
    const fs::path& cxx,
    const fs::path& output,
    bool debug,
    const std::vector<std::string>& includes,
    std::string_view operation,
    std::string_view module,
    const std::vector<std::string>& requiredSources,
    bool hostedOwner,
    BorrowedIdentifierAbi borrowed)
{
    std::vector<std::pair<fs::path, std::string>> companions;
    std::set<std::string> requiredSymbols;
    for (const fs::path path : requiredSources) {
        tools::require(path.extension() == ".pipe" && fs::is_regular_file(path) &&
            fs::weakly_canonical(path) != fs::weakly_canonical(output), "invalid module preflight source");
        const auto& snapshot = companions.emplace_back(path, tools::readFile(path, 64U << 10));
        const auto companion = parseCInterop(snapshot.second);
        for (const auto& import : companion.imports)
            requiredSymbols.insert(import.declaration.name);
    }
    tools::require(requiredSymbols.size() <= 256, "module preflight exceeds 256 symbols");
    const auto generated = generateCInterop(parseCInterop(source), entry, symbol, operation, module, requiredSymbols, hostedOwner, borrowed);
    const auto& target = findTarget(hostTargetName());
    const auto compiler = tools::nativeExecutable(cxx);
    tools::require(fs::is_regular_file(compiler), "C interop compiler is not a regular file");
    const ObjectStage stage(output);
    std::vector<std::string> arguments{
        compiler.string(), "-std=c++20", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
        "-pthread", debug ? "-O0" : "-O2", debug ? "-g1" : "-g0",
        "-x", "c++", "-c", "-", "-o", stage.object().string()
    };
    if (target.format != ObjectFormat::Coff)
        arguments.emplace_back("-fPIC");
    tools::require(includes.size() <= 16, "C interop admits at most sixteen include directories");
    for (const fs::path directory : includes) {
        tools::require(directory.is_absolute() && fs::is_directory(directory),
            "C interop requires an absolute include directory");
        arguments.push_back("-I");
        arguments.push_back(directory.string());
    }
    const auto result = profiling::measure(profiling::Phase::ObjectEmission, [&] {
        return tools::process(arguments, generated, std::chrono::seconds(30));
    });
    tools::require(result.exit == 0, "C header or object compilation failed: " + result.diagnostic);
    const auto object = tools::readFile(stage.object(), 2U << 20);
    tools::require(matchesObjectTarget(object, target),
        "C compiler did not produce a relocatable object for " + std::string(target.name));
    for (const auto& [path, snapshot] : companions)
        tools::require(tools::readFile(path, 64U << 10) == snapshot, "module preflight source changed during compilation");
    return object;
}

}
