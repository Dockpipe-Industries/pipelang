// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/regular_file_byte_source.hpp>

#if defined(__linux__)
#include <cerrno>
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

#if defined(__linux__)
    const std::string filename(path);
    const int descriptor = ::open(filename.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (descriptor < 0)
        return ByteStreamStatus::Failure(ByteStreamError::OpenFailed);

    // Keep provisional ownership local until admission succeeds.
    RegularFileByteSource candidate;
    candidate.descriptor_ = descriptor;
    struct stat metadata {};
    if (::fstat(descriptor, &metadata) != 0)
        return ByteStreamStatus::Failure(ByteStreamError::OpenFailed);
    if (!S_ISREG(metadata.st_mode))
        return ByteStreamStatus::Failure(ByteStreamError::NotRegular);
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

#if defined(__linux__)
    const auto count = ::read(descriptor_, destination.data(), destination.size());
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
#if defined(__linux__)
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
