// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CompilerProfile.hpp"
#include "../../third_party/nlohmann/json.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace pipelang::profiling {
namespace {

using Clock = std::chrono::steady_clock;
using Json = nlohmann::json;
using Nanoseconds = std::chrono::nanoseconds;
namespace fs = std::filesystem;

struct PhaseDescription {
    const char* name;
    const char* kind;
};

constexpr PhaseDescription descriptions[] = {
    {"startup", "driver"}, {"input_verification", "driver"}, {"sdk_verification", "driver"},
    {"project_discovery", "driver"}, {"parsing", "driver"}, {"binding", "driver"},
    {"type_checking", "driver"}, {"lowering", "driver"}, {"ir_emission", "driver"},
    {"generated_source_emission", "driver"}, {"compiler_subprocess", "subprocess"},
    {"object_emission", "subprocess"}, {"linking", "subprocess"}, {"debug_symbols", "subprocess"}
};
static_assert(std::size(descriptions) == static_cast<std::size_t>(Phase::Count));

struct Totals {
    std::size_t calls = 0;
    Nanoseconds wall{};
    Nanoseconds self{};
};

struct Measurement {
    std::array<Totals, std::size(descriptions)> totals{};
    Span* current = nullptr;
    bool diagnostic = false;
};

// Compiler entry points execute these phases on their invoking thread.
thread_local Measurement* measurement = nullptr;

Json processIdentityAndMemory()
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    const bool measured = GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0;
    return {{"pid", GetCurrentProcessId()}, {"parent_pid", nullptr},
            {"peak_memory_metric", "process_peak_commit_bytes"},
            {"peak_memory_bytes", measured ? Json(counters.PeakPagefileUsage) : Json(nullptr)}};
#else
    struct rusage usage{};
    const bool measured = getrusage(RUSAGE_SELF, &usage) == 0;
#ifdef __APPLE__
    constexpr std::uint64_t rssUnit = 1;
#else
    constexpr std::uint64_t rssUnit = 1024;
#endif
    return {{"pid", getpid()}, {"parent_pid", getppid()}, {"peak_memory_metric", "process_peak_rss_bytes"},
            {"peak_memory_bytes", measured ? Json(static_cast<std::uint64_t>(usage.ru_maxrss) * rssUnit) : Json(nullptr)}};
#endif
}

void publish(const fs::path& directory, const char* tool, const Measurement& sample,
             Clock::time_point started, int exit)
{
    const auto wall = std::chrono::duration_cast<Nanoseconds>(Clock::now() - started);
    auto receipt = processIdentityAndMemory();
    receipt["schema"] = "pipelang.compiler-phases.v1";
    receipt["tool"] = tool;
    receipt["wall_ns"] = wall.count();
    receipt["exit_code"] = exit;
    if (exit != 0)
        receipt["outcome"] = "failure";
    else if (sample.diagnostic)
        receipt["outcome"] = "diagnostic";
    else
        receipt["outcome"] = "success";
    auto phases = Json::array();
    for (std::size_t index = 0; index < sample.totals.size(); ++index) {
        const auto& total = sample.totals[index];
        if (total.calls > 0) {
            phases.push_back({{"name", descriptions[index].name}, {"kind", descriptions[index].kind},
                              {"calls", total.calls}, {"wall_ns", total.wall.count()}, {"self_ns", total.self.count()}});
        }
    }
    receipt["phases"] = std::move(phases);
    const auto bytes = receipt.dump() + '\n';
    const auto name = std::string(tool) + "-" + receipt.at("pid").dump() + "-" +
        std::to_string(started.time_since_epoch().count()) + ".json";
    const auto destination = directory / name;
    const auto temporary = directory / (name + ".pending");
#ifdef _WIN32
    auto* file = _wfopen(temporary.c_str(), L"wbx");
#else
    auto* file = std::fopen(temporary.c_str(), "wbx");
#endif
    if (!file)
        throw std::runtime_error("cannot create compiler phase receipt");
    const bool written = std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    const bool closed = std::fclose(file) == 0;
    if (!closed || !written)
        throw std::runtime_error("cannot finish compiler phase receipt");
    if (fs::exists(destination))
        throw std::runtime_error("compiler phase receipt already exists");
    fs::rename(temporary, destination);
}

}

Span::Span(Phase phase) : phase_(phase), active_(measurement != nullptr)
{
    if (active_) {
        parent_ = measurement->current;
        measurement->current = this;
        started_ = Clock::now();
    }
}

void Span::finish()
{
    if (!active_)
        return;
    const auto elapsed = std::chrono::duration_cast<Nanoseconds>(Clock::now() - started_);
    auto& total = measurement->totals[static_cast<std::size_t>(phase_)];
    ++total.calls;
    total.wall += elapsed;
    total.self += elapsed - nested_;
    if (parent_)
        parent_->nested_ += elapsed;
    measurement->current = parent_;
    active_ = false;
}

bool enabled()
{
    return measurement != nullptr;
}

void recordDiagnostic()
{
    if (measurement)
        measurement->diagnostic = true;
}

int run(const char* tool, Command command, int argc, char** argv)
{
#ifdef _WIN32
    const auto* setting = _wgetenv(L"PIPELANG_COMPILER_PROFILE_DIR");
#else
    const auto* setting = std::getenv("PIPELANG_COMPILER_PROFILE_DIR");
#endif
    if (!setting || !*setting)
        return command(argc, argv);

    const auto started = Clock::now();
    try {
        const fs::path directory(setting);
        if (!directory.is_absolute() || !fs::is_directory(directory))
            throw std::runtime_error("PIPELANG_COMPILER_PROFILE_DIR requires an existing absolute directory");
        Measurement sample;
        measurement = &sample;
        const int exit = command(argc, argv);
        measurement = nullptr;
        publish(directory, tool, sample, started, exit);
        return exit;
    } catch (const std::exception& error) {
        measurement = nullptr;
        std::cerr << tool << ": " << error.what() << '\n';
        return 2;
    }
}

}
