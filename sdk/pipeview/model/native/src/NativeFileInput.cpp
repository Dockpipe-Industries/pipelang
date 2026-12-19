// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeFileInput.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <vector>
#ifdef _WIN32
#include "WindowsFiles.hpp"
#endif

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace pipelang::native_app_v19 {
namespace {

using ReadResult = model::Result<model::ByteBuffer>;

#ifndef _WIN32
class InputFile {
public:
    explicit InputFile(int descriptor) : descriptor_(descriptor) {}
    InputFile(const InputFile&) = delete;
    InputFile& operator=(const InputFile&) = delete;

    ~InputFile()
    {
        if (descriptor_ >= 0)
            ::close(descriptor_);
    }

    int descriptor() const { return descriptor_; }

private:
    int descriptor_;
};
#endif

}

model::Result<model::ByteBuffer> readFileBytes(
    std::string_view path, std::int64_t maximumBytes, const model::CancellationToken& cancellation)
{
    constexpr auto cancelled = "file.cancelled";
    if (cancellation.is_cancelled())
        return ReadResult::Cancelled(cancelled);
    if (maximumBytes < 0 || static_cast<std::uint64_t>(maximumBytes) > model::maximumByteBufferBytes)
        return ReadResult::Failure("file.invalid_limit");
    if (path.empty() || path.find('\0') != std::string_view::npos)
        return ReadResult::Failure("file.invalid_path");

#ifdef _WIN32
    const auto filename = windows_files::absolutePath(path);
    if (filename.empty())
        return ReadResult::Failure("file.invalid_path");
    windows_files::File file(CreateFileW(filename.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (cancellation.is_cancelled())
        return ReadResult::Cancelled(cancelled);
    if (!file.valid())
        return ReadResult::Failure("file.open_failed");
    BY_HANDLE_FILE_INFORMATION metadata{};
    if (!GetFileInformationByHandle(file.get(), &metadata))
        return ReadResult::Failure("file.stat_failed");
    if (GetFileType(file.get()) != FILE_TYPE_DISK ||
        (metadata.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        return ReadResult::Failure("file.not_regular");
    const auto size = (static_cast<std::uint64_t>(metadata.nFileSizeHigh) << 32) | metadata.nFileSizeLow;
#else
    const std::string filename(path);
    const InputFile file(::open(filename.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW));
    if (cancellation.is_cancelled())
        return ReadResult::Cancelled(cancelled);
    if (file.descriptor() < 0)
        return ReadResult::Failure("file.open_failed");

    struct stat metadata {};
    if (::fstat(file.descriptor(), &metadata) != 0)
        return ReadResult::Failure("file.stat_failed");
    if (!S_ISREG(metadata.st_mode))
        return ReadResult::Failure("file.not_regular");
    const auto size = static_cast<std::uint64_t>(metadata.st_size);
#endif
    if (size > static_cast<std::uint64_t>(maximumBytes))
        return ReadResult::Failure("file.input_limit");

    const auto limit = static_cast<std::size_t>(maximumBytes);
    std::vector<std::uint8_t> bytes;
    if (size > 0)
        bytes.reserve(static_cast<std::size_t>(size));
    std::array<std::uint8_t, 8192> chunk;
    while (!cancellation.is_cancelled()) {
        // One extra byte distinguishes a complete exact-limit file from growth.
        const auto requested = std::min(chunk.size(), limit - bytes.size() + 1);
#ifdef _WIN32
        DWORD count = 0;
        const bool read = ReadFile(file.get(), chunk.data(), static_cast<DWORD>(requested), &count, nullptr);
        if (cancellation.is_cancelled())
            break;
        if (!read)
            return ReadResult::Failure("file.read_failed");
#else
        const auto count = ::read(file.descriptor(), chunk.data(), requested);
        if (cancellation.is_cancelled())
            break;
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0)
            return ReadResult::Failure("file.read_failed");
#endif
        if (count == 0)
            return ReadResult::Success(model::ByteBuffer(std::move(bytes)));
        if (static_cast<std::size_t>(count) > limit - bytes.size())
            return ReadResult::Failure("file.input_limit");

        bytes.insert(bytes.end(), chunk.begin(), chunk.begin() + count);
    }
    return ReadResult::Cancelled(cancelled);
}

}
