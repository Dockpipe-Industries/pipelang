// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../support/profiling/CompilerProfile.hpp"
#include "legacy.hpp"
#include "PackageCommand.hpp"
#include "SdkCommand.hpp"

#include <iostream>
#include <iterator>
#include <string_view>

#ifdef PIPELANG_NATIVE_BUILD_COMMAND
namespace {

int runInstalledTool(int argc, char** argv, bool bindings)
{
    using namespace pipelang::tools;
    Arguments arguments(argc, argv, 2);
    const auto backend = arguments.optional("--backend", "native");
    require(backend == "native", "unsupported executable build backend '" + backend +
        "'; use pipelang-modelc for C++ model generation");
    const fs::path installPath(PIPELANG_NATIVE_OBJECT_COMPILER_RELATIVE_PATH);
    if (!bindings)
        require(!installPath.empty(), "this PipeLang SDK does not include the native executable compiler");

    const auto compiler = (executablePath().parent_path() /
        (bindings ? nativeExecutable("pipelang-sdk-tool") : installPath)).lexically_normal();
    regularFile(compiler);
    const bool checkedScalar = !bindings && arguments.flag("--checked-scalar-v1");
    std::vector<std::string> invocation{compiler.string()};
    if (bindings)
        invocation.emplace_back("bindings");
    else
        invocation.emplace_back(checkedScalar ? "--checked-scalar-v1" : "--executable");
    pipelang::cli::PackageSession packages;
    const int restored = packages.restore(arguments, invocation, checkedScalar);
    if (restored != 0)
        return restored;

    auto remaining = arguments.rest();
    invocation.insert(invocation.end(), std::make_move_iterator(remaining.begin()),
                      std::make_move_iterator(remaining.end()));
    const auto result = pipelang::profiling::measure(pipelang::profiling::Phase::CompilerSubprocess, [&] {
        return process(invocation, {}, std::chrono::seconds(120));
    });
    std::cout << result.output;
    std::cerr << result.diagnostic;
    if (result.exit != 0)
        return result.exit;
    return packages.publishApplication();
}

}
#endif

static int runCommand(int argc, char** argv) {
    try {
#ifdef PIPELANG_NATIVE_BUILD_COMMAND
        if (const auto selected = pipelang::cli::dispatchSdk(argc, argv))
            return *selected;
        if (argc >= 2 && std::string_view(argv[1]) == "package")
            return pipelang::cli::PackageSession{}.command(argc, argv);
        if (argc >= 2 && std::string_view(argv[1]) == "build")
            return runInstalledTool(argc, argv, false);
        if (argc >= 2 && std::string_view(argv[1]) == "bindings")
            return runInstalledTool(argc, argv, true);
#endif
        if (argc == 2 && std::string(argv[1]) == "--version") {
            std::cout << "development unknown\n";
            return 0;
        }
        const auto status = pipelang::legacy::command({argv + 1, argv + argc}, std::cin, std::cout);
#ifdef PIPELANG_NATIVE_BUILD_COMMAND
        if (argc == 1 || (argc == 2 && std::string_view(argv[1]) == "--help"))
            std::cout << "pipelang sdk pin <dev-commit> | sdk resolve\n"
                         "pipelang build [--backend native] --source FILE --entry METHOD --output FILE [options]\n"
                         "  Build a machine-code executable. Use pipelang-modelc for C++ model generation.\n"
                         "  --checked-scalar-v1 emits a checked scalar object with a status byte and result pointer.\n"
                         "  Restored checked packages need pinned effects or publisher declarations.\n"
                         "  --resource-budget FILE selects an explicit compiler resource budget profile.\n"
                         "  --linux-shared-runtime publishes a host-ABI runtime beside the app.\n"
                         "  --llvm-clang FILE selects Clang for LLVM IR emission in place of --llc.\n"
                         "  --process-entry enables cooperative process cancellation and integer exit status.\n"
                         "  --stage FILE stages a locked project and its declared assets in a new --output directory.\n"
                         "  --local uses pipelang.local.json for one managed build. Write --output under .pipelang/local/bin/.\n"
                         "pipelang bindings --project-root DIR --entry MODEL --view FILE [options]\n"
                         "pipelang package --help  Manage locked project dependencies.\n";
#endif
        return status;
    } catch (const pipelang::legacy::Diagnostic& error) {
        std::cerr << error.file << ':' << error.start << ": error[" << error.code << "]: " << error.what() << '\n';
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "pipelang-native: " << error.what() << '\n';
        return 2;
    }
}

int main(int argc, char** argv)
{
#ifdef PIPELANG_NATIVE_BUILD_COMMAND
    constexpr const char* tool = "pipelang";
#else
    constexpr const char* tool = "pipelang-native";
#endif
    return pipelang::profiling::run(tool, runCommand, argc, argv);
}
