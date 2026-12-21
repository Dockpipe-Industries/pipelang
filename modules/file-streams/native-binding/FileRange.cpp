// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_resource_v1.h>
#include <array>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <new>
#ifdef _WIN32
#include "WindowsFileRange.hpp"
#else
#include <fcntl.h>
#ifdef __linux__
#include <linux/openat2.h>
#include <sys/syscall.h>
#endif
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
struct Descriptor {
    int fd = -1;
    bool lock(const pipelang_dependency_request_v1& input);
    ~Descriptor()
    {
        if (fd >= 0)
            ::close(fd);
    }
};

// Reject symlinks in every component. Never fall back to a weaker path lookup.
int openPhysical(const char* path, int flags)
{
#ifdef __APPLE__
    return ::open(path, flags | O_NOFOLLOW_ANY, 0600);
#else
    open_how settings{};
    settings.flags = flags;
    settings.mode = (flags & O_CREAT) ? 0600 : 0;
    settings.resolve = RESOLVE_NO_SYMLINKS;
    return static_cast<int>(::syscall(SYS_openat2, AT_FDCWD, path, &settings, sizeof(settings)));
#endif
}

int openPath(const pipelang_dependency_request_v1& input, int access)
{
    std::array<char, 4096> path{};
    if (input.size == 0 || input.size >= path.size() || input.bytes[0] != '/' ||
        std::memchr(input.bytes, 0, input.size))
        return -1;
    std::memcpy(path.data(), input.bytes, input.size);
    const int flags = O_CLOEXEC | O_NONBLOCK | access;
    const int fd = openPhysical(path.data(), flags);
    if (fd < 0)
        return -1;
    struct stat status{};
    if (::fstat(fd, &status) != 0 || !S_ISREG(status.st_mode)) {
        ::close(fd);
        return -1;
    }
    return fd;
}

bool Descriptor::lock(const pipelang_dependency_request_v1& input)
{
    fd = openPath(input, O_CREAT | O_RDWR);
    return fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) == 0;
}
}
#endif

namespace {
char lockType;
char outputType;
}

/// Read a bounded range from a physical file without following the final symlink.
PIPELANG_DEFINE_DEPENDENCY_V1(read_range)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (request->scalar < 0 || request->output_capacity > 1048576)
        return;
#ifdef _WIN32
    readRange(*request, *reply);
#else
    Descriptor file{openPath(*request, O_RDONLY)};
    if (file.fd < 0)
        return;
    auto count = ::pread(file.fd, request->output, request->output_capacity, request->scalar);
    if (count >= 0)
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, static_cast<uint64_t>(count)};
#endif
}

/// Acquire a writer lease and return its handle to the caller.
PIPELANG_DEFINE_DEPENDENCY_V1(exclusive_lock)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    auto* file = new (std::nothrow) Descriptor{};
    if (!file)
        return;
    int64_t ticket = 0;
    if (file->lock(*request) &&
        pipelang_dependency_publish_v1(request, &lockType, file,
            [](void* data) { delete static_cast<Descriptor*>(data); }, &ticket)) {
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, ticket, 0};
    } else {
        delete file;
    }
}

/// Retire the writer handle and report any release error.
PIPELANG_DEFINE_DEPENDENCY_V1(release_lock)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (pipelang_dependency_borrow_v1(request, &lockType)) {
        pipelang_dependency_retire_v1(request);
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
    }
}

/// Format the current UTC time for a signed storage request.
PIPELANG_DEFINE_DEPENDENCY_V1(utc_basic)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    auto now = std::time(nullptr);
    std::tm utc{};
    char timestamp[17]{};
    if (now == -1 || request->output_capacity < 16)
        return;
#ifdef _WIN32
    const bool converted = ::gmtime_s(&utc, &now) == 0;
#else
    const bool converted = ::gmtime_r(&now, &utc) != nullptr;
#endif
    if (converted &&
        std::strftime(timestamp, sizeof(timestamp), "%Y%m%dT%H%M%SZ", &utc) == 16) {
        std::memcpy(request->output, timestamp, 16);
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 16};
    }
}

/// Distinguish a missing file from an invalid or inaccessible path.
PIPELANG_DEFINE_DEPENDENCY_V1(file_present)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
#ifdef _WIN32
    filePresent(*request, *reply);
#else
    std::array<char, 4096> path{};
    if (request->size == 0 || request->size >= path.size() || request->bytes[0] != '/' ||
        std::memchr(request->bytes, 0, request->size))
        return;
    std::memcpy(path.data(), request->bytes, request->size);
    struct stat status{};
    if (::lstat(path.data(), &status) == 0) {
        if (S_ISREG(status.st_mode))
            *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 1, 0};
    } else if (errno == ENOENT) {
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
    }
#endif
}

/// Request durable storage for a replacement before reporting success.
PIPELANG_DEFINE_DEPENDENCY_V1(sync_replacement)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
#ifdef _WIN32
    syncReplacement(*request, *reply);
#else
    Descriptor file{openPath(*request, O_RDONLY)};
#ifdef __APPLE__
    if (file.fd < 0 || ::fcntl(file.fd, F_FULLFSYNC) != 0)
#else
    if (file.fd < 0 || ::fsync(file.fd) != 0)
#endif
        return;
    std::array<char, 4096> parent{};
    std::memcpy(parent.data(), request->bytes, request->size);
    char* last = std::strrchr(parent.data(), '/');
    if (!last)
        return;
    if (last == parent.data())
        ++last;
    *last = 0;
    Descriptor directory{openPhysical(parent.data(), O_RDONLY | O_CLOEXEC | O_DIRECTORY)};
    if (directory.fd >= 0 && ::fsync(directory.fd) == 0)
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
#endif
}

// A ticket owns one new regular file. Never append through a caller-supplied
// filename after opening it or overwrite an existing directory entry.
PIPELANG_DEFINE_DEPENDENCY_V1(create_output)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (request->scalar < 0 || request->scalar > 2147483647)
        return;
    auto* file = new (std::nothrow) Descriptor{};
    if (!file)
        return;
#ifdef _WIN32
    const bool opened = file->open(*request, Access::Create);
#else
    file->fd = openPath(*request, O_WRONLY | O_CREAT | O_EXCL);
    const bool opened = file->fd >= 0;
#endif
    if (opened && request->scalar > 0) {
#ifdef _WIN32
        LARGE_INTEGER length{};
        length.QuadPart = request->scalar;
        LARGE_INTEGER start{};
        if (!SetFilePointerEx(file->handle, length, nullptr, FILE_BEGIN) ||
            !SetEndOfFile(file->handle) || !SetFilePointerEx(file->handle, start, nullptr, FILE_BEGIN)) {
#else
        if (::ftruncate(file->fd, request->scalar) != 0) {
#endif
            delete file;
            return;
        }
    }
    int64_t ticket = 0;
    if (!opened || !pipelang_dependency_publish_v1(request, &outputType, file,
            [](void* data) { delete static_cast<Descriptor*>(data); }, &ticket)) {
        delete file;
        return;
    }
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, ticket, 0};
}

/// Append a block to the selected output while preserving partial-write errors.
PIPELANG_DEFINE_DEPENDENCY_V1(write_output)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    auto* file = static_cast<Descriptor*>(pipelang_dependency_borrow_v1(request, &outputType));
    if (!file || request->size > 1048576)
        return;
    uint64_t offset = 0;
    while (offset < request->size) {
        if (request->cancelled(request->cancellation_context)) {
            *reply = {PIPELANG_DEPENDENCY_CANCELLED_V1, 0, 0};
            return;
        }
#ifdef _WIN32
        DWORD written = 0;
        if (!WriteFile(file->handle, request->bytes + offset,
                static_cast<DWORD>(request->size - offset), &written, nullptr) || !written)
            return;
#else
        const auto written = ::write(file->fd, request->bytes + offset, request->size - offset);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            return;
#endif
        offset += written;
    }
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
}

/// Finish the output and retire the provider handle.
PIPELANG_DEFINE_DEPENDENCY_V1(finish_output)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    auto* file = static_cast<Descriptor*>(pipelang_dependency_borrow_v1(request, &outputType));
    if (!file)
        return;
#ifdef _WIN32
    const bool synced = FlushFileBuffers(file->handle);
#else
    const bool synced = ::fsync(file->fd) == 0;
#endif
    pipelang_dependency_retire_v1(request);
    if (synced)
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
}
