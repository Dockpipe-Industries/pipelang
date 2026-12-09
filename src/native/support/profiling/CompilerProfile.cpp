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
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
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

class ReceiptDirectory {
public:
    explicit ReceiptDirectory(const fs::path& requested)
    {
        if (!requested.is_absolute())
            throw std::runtime_error("PIPELANG_COMPILER_PROFILE_DIR requires an existing absolute directory");
        const auto directory = fs::canonical(requested);
#ifdef _WIN32
        if (!fs::is_directory(directory))
            throw std::runtime_error("PIPELANG_COMPILER_PROFILE_DIR requires an existing absolute directory");
        directory_ = directory;
#else
        directory_ = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (directory_ < 0)
            throw std::runtime_error("cannot open compiler profile directory");
#endif
    }

    ~ReceiptDirectory()
    {
#ifndef _WIN32
        ::close(directory_);
#endif
    }

    ReceiptDirectory(const ReceiptDirectory&) = delete;
    ReceiptDirectory& operator=(const ReceiptDirectory&) = delete;

    void publish(const std::string& name, const std::string& bytes) const
    {
        const auto pending = name + ".pending";
#ifdef _WIN32
        const auto temporary = directory_ / pending;
        const auto destination = directory_ / name;
        const auto file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            throw std::runtime_error("cannot create compiler phase receipt");
        DWORD written = 0;
        const bool complete = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
            written == bytes.size();
        const bool closed = CloseHandle(file);
        const bool published = complete && closed && MoveFileExW(temporary.c_str(), destination.c_str(), 0);
        if (!published)
            DeleteFileW(temporary.c_str());
#else
        const auto fd = ::openat(directory_, pending.c_str(),
            O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR);
        if (fd < 0)
            throw std::runtime_error("cannot create compiler phase receipt");
        auto* file = ::fdopen(fd, "wb");
        bool complete = false;
        if (file) {
            const bool written = std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
            complete = std::fclose(file) == 0 && written;
        } else {
            ::close(fd);
        }

        // Publish only a complete file. A pre-existing destination is left intact.
        const bool published = complete &&
            ::linkat(directory_, pending.c_str(), directory_, name.c_str(), 0) == 0;
        ::unlinkat(directory_, pending.c_str(), 0);
#endif
        if (!published)
            throw std::runtime_error("cannot publish compiler phase receipt");
    }

private:
#ifdef _WIN32
    fs::path directory_;
#else
    int directory_ = -1;
#endif
};

void publish(const ReceiptDirectory& directory, const char* tool, const Measurement& sample,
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
    directory.publish(name, bytes);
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
        const ReceiptDirectory directory(setting);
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
