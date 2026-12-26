// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/regular_file_byte_source.hpp>

#include <cerrno>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#elif defined(__linux__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace pipelang::model {
namespace {

template<class ResultType>
ResultType interrupted(ByteStreamError error)
{
    if (error == ByteStreamError::Cancelled)
        return ResultType::Cancelled(error);
    return ResultType::Failure(error);
}

}

RegularFileByteSource::~RegularFileByteSource()
{
    close();
}

ByteStreamStatus RegularFileByteSource::open(std::string_view path, const ByteStreamContext& context)
{
    if (const auto stop = context.interruption(); stop != ByteStreamError::None)
        return interrupted<ByteStreamStatus>(stop);
    if (descriptor_ >= 0)
        return ByteStreamStatus::Failure(ByteStreamError::AlreadyOpen);
    if (path.empty() || path.size() > maximumStringBytes || path.find('\0') != std::string_view::npos)
        return ByteStreamStatus::Failure(ByteStreamError::InvalidPath);

#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
    // File admission is host-specific. EOF and interruption semantics are shared.
#if defined(_WIN32)
    // Open the final component itself. Verify the held handle before handing
    // ownership to the CRT so a name change cannot redirect a later read.
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(),
        static_cast<int>(path.size()), nullptr, 0);
    if (length == 0)
        return ByteStreamStatus::Failure(ByteStreamError::InvalidPath);
    std::wstring filename(length, L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(),
            static_cast<int>(path.size()), filename.data(), length) != length)
        return ByteStreamStatus::Failure(ByteStreamError::InvalidPath);

    const HANDLE handle = CreateFileW(filename.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return ByteStreamStatus::Failure(ByteStreamError::OpenFailed);

    BY_HANDLE_FILE_INFORMATION metadata{};
    if (GetFileType(handle) != FILE_TYPE_DISK) {
        CloseHandle(handle);
        return ByteStreamStatus::Failure(ByteStreamError::NotRegular);
    }
    if (!GetFileInformationByHandle(handle, &metadata) ||
        (metadata.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        CloseHandle(handle);
        return ByteStreamStatus::Failure(ByteStreamError::OpenFailed);
    }
    if (metadata.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        CloseHandle(handle);
        return ByteStreamStatus::Failure(ByteStreamError::NotRegular);
    }
    const int descriptor = _open_osfhandle(reinterpret_cast<std::intptr_t>(handle),
        _O_RDONLY | _O_BINARY | _O_NOINHERIT);
    if (descriptor < 0) {
        CloseHandle(handle);
        return ByteStreamStatus::Failure(ByteStreamError::OpenFailed);
    }
#else
    const std::string filename(path);
    const int descriptor = ::open(filename.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (descriptor < 0)
        return ByteStreamStatus::Failure(ByteStreamError::OpenFailed);
#endif

    // Keep provisional ownership local until admission succeeds.
    RegularFileByteSource candidate;
    candidate.descriptor_ = descriptor;
#ifndef _WIN32
    struct stat metadata {};
    if (::fstat(descriptor, &metadata) != 0)
        return ByteStreamStatus::Failure(ByteStreamError::OpenFailed);
    if (!S_ISREG(metadata.st_mode))
        return ByteStreamStatus::Failure(ByteStreamError::NotRegular);
#endif
    if (const auto stop = context.interruption(); stop != ByteStreamError::None)
        return interrupted<ByteStreamStatus>(stop);
    descriptor_ = std::exchange(candidate.descriptor_, -1);
    atEnd_ = false;
    return ByteStreamStatus::Success();
#else
    return ByteStreamStatus::Failure(ByteStreamError::Unsupported);
#endif
}

ByteStreamIo RegularFileByteSource::readSome(std::span<std::uint8_t> destination,
                                             const ByteStreamContext& context)
{
    if (const auto stop = context.interruption(); stop != ByteStreamError::None)
        return interrupted<ByteStreamIo>(stop);
    if (descriptor_ < 0)
        return ByteStreamIo::Failure(ByteStreamError::Closed);
    if (destination.empty() || destination.size() > maximumByteBufferBytes)
        return ByteStreamIo::Failure(ByteStreamError::InvalidLimits);
    if (atEnd_)
        return ByteStreamIo::Success({ByteStreamStep::End, 0});

#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
#ifdef _WIN32
    const auto count = _read(descriptor_, destination.data(), static_cast<unsigned>(destination.size()));
#else
    const auto count = ::read(descriptor_, destination.data(), destination.size());
#endif
    if (count < 0) {
        if (errno == EINTR || errno == EAGAIN)
            return ByteStreamIo::Success({ByteStreamStep::WouldBlock, 0});
        return ByteStreamIo::Failure(ByteStreamError::ReadFailed);
    }
    if (count == 0) {
        atEnd_ = true;
        return ByteStreamIo::Success({ByteStreamStep::End, 0});
    }
    return ByteStreamIo::Success({ByteStreamStep::Progress, static_cast<std::size_t>(count)});
#else
    return ByteStreamIo::Failure(ByteStreamError::Unsupported);
#endif
}

ByteStreamStatus RegularFileByteSource::close() noexcept
{
    const int descriptor = std::exchange(descriptor_, -1);
#if defined(_WIN32)
    if (descriptor >= 0 && _close(descriptor) != 0)
        return ByteStreamStatus::Failure(ByteStreamError::CloseFailed);
#elif defined(__linux__) || defined(__APPLE__)
    // Linux releases the descriptor even when close reports EINTR. Retrying
    // could close an unrelated descriptor that reused the same number.
    if (descriptor >= 0 && ::close(descriptor) != 0)
        return ByteStreamStatus::Failure(ByteStreamError::CloseFailed);
#else
    (void)descriptor;
#endif
    return ByteStreamStatus::Success();
}

}
