// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_resource_v1.h>
#include <pipelang/native/SocketPlatform.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <thread>

#ifdef __linux__
#include "../../../sdk/pipeview/model/native/src/NativeProcess.hpp"
#include <arpa/inet.h>
#endif

#ifdef _WIN32
#include <sddl.h>
#else
#include <netdb.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

namespace {
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using Request = pipelang_dependency_request_v1;
using Reply = pipelang_dependency_reply_v1;

bool cancelled(const Request& request, Reply& reply)
{
    if (!request.cancelled(request.cancellation_context))
        return false;
    reply = {PIPELANG_DEPENDENCY_CANCELLED_V1, 0, 0};
    return true;
}

bool outputPath(const Request& request, Reply& reply, const fs::path& path)
{
    const auto text = path.generic_u8string();
    if (text.empty() || text.size() > request.output_capacity)
        return false;
    std::memcpy(request.output, text.data(), text.size());
    reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, text.size()};
    return true;
}

char directoryType;

struct TemporaryDirectory {
    fs::path path;

    bool create(const fs::path& root)
    {
#ifdef _WIN32
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
                L"D:P(A;OICI;FA;;;OW)", SDDL_REVISION_1, &descriptor, nullptr))
            return false;
        const std::unique_ptr<void, decltype(&LocalFree)> owner(descriptor, LocalFree);
        SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
        std::random_device random;
        for (int attempt = 0; attempt < 16; ++attempt) {
            auto candidate = root / ("pipelang-" + std::to_string(random()) + "-" + std::to_string(random()));
            if (CreateDirectoryW(candidate.c_str(), &attributes)) {
                path = std::move(candidate);
                return true;
            }
            if (GetLastError() != ERROR_ALREADY_EXISTS)
                break;
        }
        return false;
#else
        auto pattern = (root / "pipelang-XXXXXXXX").string();
        if (!::mkdtemp(pattern.data()))
            return false;
        path = pattern;
        return true;
#endif
    }

    bool clear() noexcept
    {
        if (path.empty())
            return true;
        try {
            if (!fs::is_directory(fs::symlink_status(path)))
                return false;
            // Only flat files in this invocation's own directory may be removed.
            for (const auto& item : fs::directory_iterator(path)) {
                if (!fs::is_regular_file(item.symlink_status()) || !fs::remove(item.path()))
                    return false;
            }
            if (!fs::remove(path))
                return false;
            path.clear();
            return true;
        } catch (...) {
            return false;
        }
    }

    ~TemporaryDirectory() { clear(); }
};

struct Lookup {
    std::array<char, 254> host{};
#ifdef __linux__
    pipelang::model::CancellationSource stop;
    std::int64_t timeout = 0;
#endif
    std::atomic<std::int64_t> address{-1};
};

std::atomic<unsigned> activeLookups{0};

#ifdef __linux__
// The static application cannot safely load NSS plug-ins built against the
// host's dynamic libc. Use the host's NSS client under SDK process supervision.
std::int64_t resolveHost(const Lookup& lookup)
{
    using namespace pipelang::native_app_v19;
    // Namespace-local hosts remain resolvable when loopback is the only interface.
    const std::array<std::string_view, 4> arguments{"-A", "ahostsv4", "--", lookup.host.data()};
    const auto started = std::chrono::steady_clock::now();
    auto result = runProcess("/usr/bin/getent", arguments, "/", lookup.timeout,
        65536, 1024, lookup.stop.token());
    // Older GNU getent rejects -A with EX_USAGE before attempting a lookup.
    // Never retry a DNS failure or give the second process a fresh deadline.
    if (result.outcome == ProcessOutcome::Exited && result.exitCode == 64 && !result.cleanupError &&
        result.standardOutput.bytes.empty() && !result.standardOutput.truncated) {
        const auto elapsed = std::chrono::ceil<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started);
        if (elapsed.count() >= lookup.timeout)
            return 0;

        result = runProcess("/usr/bin/getent", std::span(arguments).subspan(1), "/",
            lookup.timeout - elapsed.count(), 65536, 1024, lookup.stop.token());
    }
    if (result.outcome != ProcessOutcome::Exited || result.exitCode || result.cleanupError ||
        result.standardOutput.truncated)
        return 0;
    const auto& rows = result.standardOutput.bytes;
    const auto separator = rows.find_first_of(" \t");
    if (separator == std::string::npos || separator >= INET_ADDRSTRLEN)
        return 0;
    in_addr address{};
    if (::inet_pton(AF_INET, rows.substr(0, separator).c_str(), &address) != 1)
        return 0;
    return ntohl(address.s_addr);
}
#endif

void resolve(const std::shared_ptr<Lookup>& lookup) noexcept
{
#ifdef __linux__
    try {
        lookup->address = resolveHost(*lookup);
    } catch (...) {
        lookup->address = 0;
    }
#else
#ifdef _WIN32
    pipelang::sockets::Winsock sockets;
    if (sockets.error) {
        lookup->address = 0;
        --activeLookups;
        return;
    }
#endif
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* entries = nullptr;
    std::int64_t selected = 0;
    if (getaddrinfo(lookup->host.data(), nullptr, &hints, &entries) == 0) {
        if (entries && entries->ai_addrlen >= sizeof(sockaddr_in))
            selected = ntohl(reinterpret_cast<sockaddr_in*>(entries->ai_addr)->sin_addr.s_addr);
        freeaddrinfo(entries);
    }
    lookup->address = selected;
#endif
    --activeLookups;
}

template<auto Worker>
void resolveWithDeadline(const Request* request, Reply* reply)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (!request->size || request->size > 253 || std::memchr(request->bytes, 0, request->size) ||
        request->scalar <= 0 || request->scalar > 30000 || cancelled(*request, *reply))
        return;
    if (activeLookups.fetch_add(1) >= 16) {
        --activeLookups;
        return;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(request->scalar);
    std::shared_ptr<Lookup> query;
    try {
        query = std::make_shared<Lookup>();
        std::memcpy(query->host.data(), request->bytes, request->size);
#ifdef __linux__
        query->timeout = request->scalar;
#endif
        // NSS may outlive the call. Workers own only copied data and retain a
        // bounded slot until the platform finishes. No borrowed callback escapes.
        std::thread worker(Worker, query);
        worker.detach();
    } catch (...) {
        --activeLookups;
        return;
    }
    while (query->address < 0 && std::chrono::steady_clock::now() < deadline) {
        if (cancelled(*request, *reply)) {
#ifdef __linux__
            query->stop.cancel();
#endif
            return;
        }
        std::this_thread::sleep_for(2ms);
    }
    const auto address = query->address.load();
    if (address > 0 && !cancelled(*request, *reply))
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, address, 0};
}

}

/// Resolve the supplied host under the request deadline and cancellation policy.
PIPELANG_DEFINE_DEPENDENCY_V1(resolve_ipv4)
{
    resolveWithDeadline<resolve>(request, reply);
}

/// Wait for the requested interval while observing cancellation.
PIPELANG_DEFINE_DEPENDENCY_V1(wait_milliseconds)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (request->scalar < 0 || request->scalar > 60000)
        return;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(request->scalar);
    while (std::chrono::steady_clock::now() < deadline) {
        if (cancelled(*request, *reply))
            return;
        std::this_thread::sleep_until(std::min(deadline, std::chrono::steady_clock::now() + 10ms));
    }
    if (!cancelled(*request, *reply))
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
}

// A clean Windows child needs the OS installation directory for Winsock.
// Read it from the OS so a parent environment cannot substitute another path.
PIPELANG_DEFINE_DEPENDENCY_V1(system_root)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (cancelled(*request, *reply))
        return;
#ifdef _WIN32
    if (!request->output_capacity)
        return;
    std::array<wchar_t, MAX_PATH + 1> directory{};
    const auto size = GetSystemWindowsDirectoryW(directory.data(), static_cast<UINT>(directory.size()));
    if (!size || size >= directory.size())
        return;
    const auto bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, directory.data(),
        static_cast<int>(size), reinterpret_cast<char*>(request->output),
        static_cast<int>(std::min<std::size_t>(request->output_capacity, 4 * MAX_PATH)), nullptr, nullptr);
    if (bytes > 0)
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, static_cast<std::size_t>(bytes)};
#else
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
#endif
}

/// Return the path of the running application.
PIPELANG_DEFINE_DEPENDENCY_V1(current_executable)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    try {
#ifdef _WIN32
        std::wstring path(32768, L'\0');
        const auto size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (size == 0 || size >= path.size())
            return;
        path.resize(size);
#elif defined(__APPLE__)
        std::string path(32768, '\0');
        std::uint32_t size = path.size();
        if (_NSGetExecutablePath(path.data(), &size))
            return;
        path.resize(std::strlen(path.c_str()));
#else
        const auto path = "/proc/self/exe";
#endif
        outputPath(*request, *reply, fs::canonical(path));
    } catch (...) {
        return;
    }
}

/// Allocate a temporary directory and retain its cleanup handle.
PIPELANG_DEFINE_DEPENDENCY_V1(temporary_directory)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    try {
        auto directory = std::make_unique<TemporaryDirectory>();
        if (!directory->create(fs::canonical(fs::temp_directory_path())) || !outputPath(*request, *reply, directory->path))
            return;
        if (!pipelang_dependency_publish_v1(request, &directoryType, directory.get(),
            [](void* data) { delete static_cast<TemporaryDirectory*>(data); }, &reply->scalar)) {
            *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
            return;
        }
        directory.release();
    } catch (...) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    }
}

/// Release the directory associated with a temporary resource handle.
PIPELANG_DEFINE_DEPENDENCY_V1(release_directory)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    auto* directory = static_cast<TemporaryDirectory*>(pipelang_dependency_borrow_v1(request, &directoryType));
    if (directory && directory->clear()) {
        pipelang_dependency_retire_v1(request);
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
    }
}

#include "StandardOutput.hpp"
#include "PhysicalFiles.hpp"
#ifndef PIPELANG_TRANSFER_CLIENT
#include "Environment.hpp"
#endif
