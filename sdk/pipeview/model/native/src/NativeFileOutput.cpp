// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeFileOutput.hpp"
#ifdef _WIN32
#include "WindowsFiles.hpp"
#endif

#ifndef _WIN32
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace pipelang::native_app_v19 {
namespace {

using WriteResult = model::Result<void>;
constexpr auto cancelled = "file.cancelled";
constexpr std::string_view stagingPrefix = ".pipelang-output-";

#ifndef _WIN32
bool syncDescriptor(int descriptor)
{
    int status;
    do {
#ifdef __APPLE__
        // Durable writes must fail if the device cannot flush its write cache.
        status = ::fcntl(descriptor, F_FULLFSYNC);
#else
        status = ::fsync(descriptor);
#endif
    } while (status != 0 && errno == EINTR);
    return status == 0;
}

class OutputDirectory {
public:
    explicit OutputDirectory(const std::string& path)
        : descriptor_(::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC))
    {
    }

    OutputDirectory(const OutputDirectory&) = delete;
    OutputDirectory& operator=(const OutputDirectory&) = delete;

    ~OutputDirectory()
    {
        if (descriptor_ >= 0)
            ::close(descriptor_);
    }

    int descriptor() const { return descriptor_; }

private:
    int descriptor_;
};

class StagedOutput {
public:
    explicit StagedOutput(int directory) : directory_(directory) {}

    StagedOutput(const StagedOutput&) = delete;
    StagedOutput& operator=(const StagedOutput&) = delete;

    ~StagedOutput()
    {
        close();
        discard();
    }

    bool create(const model::CancellationToken& cancellation)
    {
        static std::atomic<unsigned long long> sequence{0};
        for (int attempt = 0; attempt < 128 && !cancellation.is_cancelled(); ++attempt) {
            const auto id = sequence.fetch_add(1, std::memory_order_relaxed);
            std::snprintf(name_, sizeof(name_), "%s%lld-%llu", stagingPrefix.data(),
                          static_cast<long long>(::getpid()), id);

            descriptor_ = ::openat(directory_, name_, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
            if (descriptor_ >= 0) {
                unpublished_ = true;
                return true;
            }
            if (errno != EEXIST && errno != EINTR)
                break;
        }
        return false;
    }

    int descriptor() const { return descriptor_; }

    bool close()
    {
        if (descriptor_ < 0)
            return true;

        const int descriptor = descriptor_;
        descriptor_ = -1;
        return ::close(descriptor) == 0;
    }

    bool publish(const std::string& destination)
    {
        if (::renameat(directory_, name_, directory_, destination.c_str()) != 0)
            return false;

        unpublished_ = false;
        return true;
    }

    WriteResult abort(std::string_view reason)
    {
        const bool closed = close();
        const bool removed = discard();
        if (!closed || !removed)
            return WriteResult::Failure("file.cleanup_failed (" + std::string(reason) + ")");
        if (reason == cancelled)
            return WriteResult::Cancelled(cancelled);

        return WriteResult::Failure(std::string(reason));
    }

private:
    bool discard()
    {
        if (!unpublished_)
            return true;
        if (::unlinkat(directory_, name_, 0) != 0 && errno != ENOENT)
            return false;

        unpublished_ = false;
        return true;
    }

    int directory_;
    int descriptor_ = -1;
    char name_[80]{};
    bool unpublished_ = false;
};
#endif

}

model::Result<void> writeFileBytesAtomic(std::string_view path, std::span<const std::uint8_t> bytes,
                                        std::int64_t maximumBytes, const model::CancellationToken& cancellation,
                                        FilePublication publication)
{
    if (cancellation.is_cancelled())
        return WriteResult::Cancelled(cancelled);
    if (maximumBytes < 0 || static_cast<std::uint64_t>(maximumBytes) > model::maximumByteBufferBytes)
        return WriteResult::Failure("file.invalid_limit");
    if (bytes.size() > static_cast<std::uint64_t>(maximumBytes))
        return WriteResult::Failure("file.output_limit");

#ifdef _WIN32
    const auto separator = path.find_last_of("/\\");
#else
    const auto separator = path.find_last_of('/');
#endif
    const auto name = separator == std::string_view::npos ? path : path.substr(separator + 1);
    if (name.empty() || name == "." || name == ".." || name.starts_with(stagingPrefix) ||
        path.find('\0') != std::string_view::npos)
        return WriteResult::Failure("file.invalid_path");

#ifdef _WIN32
    // Windows replacement flushes the staged file but does not sync the directory entry.
    if (publication == FilePublication::Durable)
        return WriteResult::Failure("file.unsupported");
    return windows_files::replace(windows_files::absolutePath(path), bytes, cancellation);
#else
    const std::string parent(separator == std::string_view::npos ? "." : path.substr(0, separator + 1));
    const std::string destination(name);
    const OutputDirectory directory(parent);
    if (cancellation.is_cancelled())
        return WriteResult::Cancelled(cancelled);
    if (directory.descriptor() < 0)
        return WriteResult::Failure("file.open_failed");

    StagedOutput stage(directory.descriptor());
    if (!stage.create(cancellation)) {
        if (cancellation.is_cancelled())
            return WriteResult::Cancelled(cancelled);

        return WriteResult::Failure("file.stage_failed");
    }

    while (!bytes.empty() && !cancellation.is_cancelled()) {
        const auto written = ::write(stage.descriptor(), bytes.data(), bytes.size());
        if (cancellation.is_cancelled())
            return stage.abort(cancelled);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            return stage.abort("file.write_failed");

        bytes = bytes.subspan(static_cast<std::size_t>(written));
    }
    if (cancellation.is_cancelled())
        return stage.abort(cancelled);
    if (publication == FilePublication::Durable && !syncDescriptor(stage.descriptor()))
        return stage.abort("file.sync_failed");
    if (!stage.close())
        return stage.abort("file.close_failed");
    if (cancellation.is_cancelled())
        return stage.abort(cancelled);
    if (!stage.publish(destination))
        return stage.abort("file.publish_failed");

    // Rename has committed visibility. Finish the directory sync even on late cancellation.
    if (publication == FilePublication::Durable && !syncDescriptor(directory.descriptor()))
        return WriteResult::Failure("file.durability_unknown");

    return WriteResult::Success();
#endif
}

}
