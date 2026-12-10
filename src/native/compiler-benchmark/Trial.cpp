// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Trial.hpp"

#include <cstdlib>

namespace pipelang::benchmark {
namespace {
using Clock = std::chrono::steady_clock;

void setEnvironment(const std::string& name, const std::string& value) {
#ifdef _WIN32
    const int result = ::_putenv_s(name.c_str(), value.c_str());
#else
    const int result = ::setenv(name.c_str(), value.c_str(), 1);
#endif
    tools::require(result == 0, "cannot set benchmark environment variable: " + name);
}

std::string statusFor(std::string_view error) {
    if (error.find("timed out") != std::string_view::npos)
        return "timeout";
    return "failed";
}

Json readReceipt(const fs::path& path) {
    if (!fs::exists(path))
        return Json::object();
    return tools::parseJson(tools::readFile(path, 1U << 20));
}

void copyMetric(Json& result, const Json& containment) {
    result["peak_allocated_bytes"] = containment.value("peak_allocated_bytes", Json(nullptr));
    result["retained_allocated_bytes"] = containment.value("allocated_bytes", Json(nullptr));
    if (containment.contains("kernel_reported_peak_bytes")) {
        result["peak_memory_bytes"] = containment.at("kernel_reported_peak_bytes");
        result["peak_memory_metric"] = "windows-job-peak-commit";
    } else if (containment.contains("aggregate_peak_bytes")) {
        result["peak_memory_bytes"] = containment.at("aggregate_peak_bytes");
        const auto policy = containment.value("policy", "");
        result["peak_memory_metric"] = policy == "macos.sampled-tree.v1"
            ? "macos-sampled-tree-resident"
            : "linux-cgroup-memory-peak";
    }
}

void checkProgram(const Json& plan, const fs::path& output) {
    const std::string program = plan.value("program", "");
    if (program.empty())
        return;
    for (const auto& check : plan.at("expected_values")) {
        const int input = check[0].get<int>();
        const auto expected = std::to_string(check[1].get<std::int64_t>()) + "\n";
        const auto actual = tools::process({program, std::to_string(input)}, {}, std::chrono::seconds(5));
        tools::atomicWrite(output / ("program-" + std::to_string(input) + ".stdout"), actual.output);
        tools::atomicWrite(output / ("program-" + std::to_string(input) + ".stderr"), actual.diagnostic);
        tools::require(actual.exit == 0 && normalizeNewline(actual.output) == expected,
            "executable output differs for input " + std::to_string(input));
    }
}

bool debugBundlePath(const fs::path& path) {
    for (const auto& component : path) {
        if (component.extension() == ".dSYM")
            return true;
    }
    return false;
}
}

std::string normalizeNewline(std::string text) {
    if (text.ends_with("\r\n"))
        text.erase(text.size() - 2, 1);
    return text;
}

Json inventory(const fs::path& root, const fs::path& executable) {
    std::uint64_t fileCount = 0;
    std::uint64_t totalBytes = 0;
    std::uint64_t executableBytes = 0;
    std::uint64_t objectBytes = 0;
    std::uint64_t libraryBytes = 0;
    std::uint64_t debugBytes = 0;
    std::uint64_t metadataBytes = 0;
    if (!root.empty() && fs::exists(root)) {
        for (auto file = fs::recursive_directory_iterator(root); file != fs::recursive_directory_iterator(); ++file) {
            const auto path = file->path();
            if (tools::symbolicPath(path)) {
                file.disable_recursion_pending();
                continue;
            }
            if (!file->is_regular_file())
                continue;
            const auto bytes = file->file_size();
            ++fileCount;
            totalBytes += bytes;
            const auto extension = path.extension();
            if (path == executable || extension == ".exe")
                executableBytes += bytes;
            else if (extension == ".o" || extension == ".obj")
                objectBytes += bytes;
            else if (extension == ".a" || extension == ".lib" || extension == ".so" ||
                     extension == ".dylib" || extension == ".dll" ||
                     path.filename() == "libpipelang_native_app_runtime.so.19")
                libraryBytes += bytes;
            else if (extension == ".pdb" || extension == ".debug" || debugBundlePath(path))
                debugBytes += bytes;
            else if (extension == ".rmeta")
                metadataBytes += bytes;
        }
    }
    return {{"file_count", fileCount}, {"total_bytes", totalBytes},
            {"executable_bytes", executableBytes}, {"object_bytes", objectBytes},
            {"library_bytes", libraryBytes}, {"debug_bytes", debugBytes}, {"metadata_bytes", metadataBytes}};
}

int runCommand(const fs::path& planPath) {
    const auto plan = readReceipt(planPath);
    const auto output = planPath.parent_path();
    fs::current_path(plan.at("working_directory").get<std::string>());
    for (const auto& [name, value] : plan.at("environment").items())
        setEnvironment(name, value.get<std::string>());
    std::string input;
    if (!plan.at("stdin").get<std::string>().empty())
        input = tools::readFile(plan.at("stdin").get<std::string>(), 1U << 20);

    Json result{{"outcome", "failed"}, {"wall_ns", nullptr}, {"exit", nullptr}};
    const auto start = Clock::now();
    try {
        const auto execution = tools::process(plan.at("command").get<std::vector<std::string>>(),
            input, std::chrono::seconds(plan.at("timeout_s").get<unsigned>()), 32U << 20, 1U << 20);
        result["wall_ns"] = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        result["exit"] = execution.exit;
        tools::atomicWrite(output / "command.stdout", execution.output);
        tools::atomicWrite(output / "command.stderr", execution.diagnostic);
        tools::require(execution.exit == 0, "compiler exited with status " + std::to_string(execution.exit));
        if (plan.at("analyze").get<bool>()) {
            const auto response = tools::parseJson(execution.output, 32U << 20);
            tools::require(response.at("ok") == true && response.at("diagnostics").empty(),
                "analysis returned diagnostics");
        }
        const fs::path expectedOutput = plan.at("expected_output").get<std::string>();
        if (!expectedOutput.empty())
            tools::require(fs::is_regular_file(expectedOutput) && fs::file_size(expectedOutput) > 0,
                           "compiler did not publish a nonempty artifact");
        checkProgram(plan, output);
        result["outcome"] = "success";
    } catch (const std::exception& error) {
        if (result["wall_ns"].is_null())
            result["wall_ns"] = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        result["outcome"] = statusFor(error.what());
        result["error"] = error.what();
    }
    tools::atomicWrite(output / "command.json", tools::canonical(result));
    return result.at("outcome") == "success" ? 0 : 1;
}

Json measure(const fs::path& runner, const Trial& trial) {
    fs::create_directories(trial.directory);
    const auto planPath = trial.directory / "plan.json";
    tools::atomicWrite(planPath, tools::canonical({
        {"working_directory", trial.workingDirectory.string()}, {"stdin", trial.standardInput.string()},
        {"program", trial.program.string()}, {"expected_output", trial.expectedOutput.string()},
        {"expected_values", trial.expectedValues}, {"analyze", trial.analyze},
        {"timeout_s", trial.seconds}, {"environment", trial.environment}, {"command", trial.command}}));
    const auto containmentPath = trial.directory / "containment";
    const auto estate = trial.directory.parent_path();

    Json result;
    std::string transportFailure;
    int transportExit = -1;
    try {
        const auto launcher = tools::process({runner.string(), "unit", "--output", containmentPath.string(),
            "--estate", estate.string(), "--timeout", std::to_string(trial.seconds + 10), "--",
            tools::executablePath().string(), "--run-command", planPath.string()}, {},
            std::chrono::seconds(trial.seconds + 40));
        transportExit = launcher.exit;
        tools::atomicWrite(trial.directory / "containment.stdout", launcher.output);
        tools::atomicWrite(trial.directory / "containment.stderr", launcher.diagnostic);
    } catch (const std::exception& error) {
        transportFailure = error.what();
    }
    result = readReceipt(trial.directory / "command.json");
    const auto containment = readReceipt(trial.directory / "containment.json");
    if (result.empty()) {
        const auto error = containment.value("error", transportFailure);
        result = {{"wall_ns", nullptr}, {"exit", nullptr},
                  {"outcome", statusFor(error)}, {"error", error}};
    }
    if (transportExit != 0 && result.at("outcome") == "success") {
        result["outcome"] = "failed";
        result["error"] = "containment did not accept the compiler result";
    }
    result["evidence"] = trial.directory.parent_path().filename().string() + "/" +
        trial.directory.filename().string();
    result["timeout_s"] = trial.seconds;
    result["containment_timeout_s"] = trial.seconds + 10;
    result["peak_memory_bytes"] = nullptr;
    result["peak_memory_metric"] = nullptr;
    copyMetric(result, containment);
    result["artifacts"] = inventory(trial.expectedOutput.empty() ? fs::path{} : trial.expectedOutput.parent_path(), trial.program);
    const auto cache = inventory(trial.cache);
    result["artifacts"]["cache_bytes"] = cache.at("total_bytes");
    result["artifacts"]["cache_file_count"] = cache.at("file_count");
    return result;
}
}
