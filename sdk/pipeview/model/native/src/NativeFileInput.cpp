// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeFileInput.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <vector>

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
    return ReadResult::Failure("file.unsupported");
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
    if (metadata.st_size > maximumBytes)
        return ReadResult::Failure("file.input_limit");

    const auto limit = static_cast<std::size_t>(maximumBytes);
    std::vector<std::uint8_t> bytes;
    if (metadata.st_size > 0)
        bytes.reserve(static_cast<std::size_t>(metadata.st_size));
    std::array<std::uint8_t, 8192> chunk;
    while (!cancellation.is_cancelled()) {
        // One extra byte distinguishes a complete exact-limit file from growth.
        const auto requested = std::min(chunk.size(), limit - bytes.size() + 1);
        const auto count = ::read(file.descriptor(), chunk.data(), requested);
        if (cancellation.is_cancelled())
            break;
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0)
            return ReadResult::Failure("file.read_failed");
        if (count == 0)
            return ReadResult::Success(model::ByteBuffer(std::move(bytes)));
        if (static_cast<std::size_t>(count) > limit - bytes.size())
            return ReadResult::Failure("file.input_limit");

        bytes.insert(bytes.end(), chunk.begin(), chunk.begin() + count);
    }
    return ReadResult::Cancelled(cancelled);
#endif
}

}
