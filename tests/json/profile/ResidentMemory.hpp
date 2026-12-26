// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#ifdef __APPLE__
#include <mach/mach.h>
#else
#include <fstream>
#include <unistd.h>
#endif
#endif

namespace json_profile {
#ifdef _WIN32
inline PROCESS_MEMORY_COUNTERS processMemory() {
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        throw std::runtime_error("process working set unavailable");
    return counters;
}
#endif

inline std::uint64_t residentKiB() {
#ifdef _WIN32
    return processMemory().WorkingSetSize / 1024;
#elif defined(__APPLE__)
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
                  reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS)
        throw std::runtime_error("resident task size unavailable");
    return info.resident_size / 1024;
#else
    std::ifstream status("/proc/self/statm");
    std::uint64_t virtualPages = 0;
    std::uint64_t residentPages = 0;
    const auto pageSize = ::sysconf(_SC_PAGESIZE);
    if (!(status >> virtualPages >> residentPages) || pageSize <= 0)
        throw std::runtime_error("statm unavailable");
    return residentPages * pageSize / 1024;
#endif
}

inline std::uint64_t peakResidentKiB() {
#ifdef _WIN32
    return processMemory().PeakWorkingSetSize / 1024;
#else
    rusage usage{};
    if (::getrusage(RUSAGE_SELF, &usage) != 0 || usage.ru_maxrss <= 0)
        throw std::runtime_error("peak resident size unavailable");
#ifdef __APPLE__
    return usage.ru_maxrss / 1024;
#else
    return usage.ru_maxrss;
#endif
#endif
}
}
