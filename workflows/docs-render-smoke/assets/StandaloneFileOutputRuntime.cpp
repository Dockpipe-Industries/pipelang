// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeFileOutput.hpp"

#include <array>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

namespace {

namespace fs = std::filesystem;
using pipelang::model::CancellationSource;
using pipelang::model::maximumByteBufferBytes;
using pipelang::native_app_v19::FilePublication;
using pipelang::native_app_v19::writeFileBytesAtomic;

enum class Injection {
    None, PartialWrite, CancelDuringWrite, Publication, Cleanup, CancelAfterPublish,
    FileSync, DirectorySync, InterruptSync
};

enum class Step { FileSync, Rename, DirectorySync };
std::vector<Step> steps;

Injection injection = Injection::None;
CancellationSource* source = nullptr;
bool wrotePartial = false;

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

std::string contents(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    require(input.is_open(), "output fixture could not be read");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

std::size_t countDescriptors()
{
    return static_cast<std::size_t>(
        std::distance(fs::directory_iterator("/proc/self/fd"), fs::directory_iterator{}));
}

std::vector<fs::path> stagingFiles(const fs::path& root)
{
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(root)) {
        if (entry.path().filename().string().starts_with(".pipelang-output-"))
            files.push_back(entry.path());
    }
    return files;
}

}

extern "C" ssize_t __real_write(int descriptor, const void* data, size_t count);
extern "C" int __real_fsync(int descriptor);
extern "C" int __real_renameat(int from, const char* previous, int to, const char* next);
extern "C" int __real_unlinkat(int directory, const char* name, int flags);

extern "C" ssize_t __wrap_write(int descriptor, const void* data, size_t count)
{
    if (injection == Injection::CancelDuringWrite) {
        const auto written = __real_write(descriptor, data, 1);
        source->cancel();
        return written;
    }
    if (injection == Injection::PartialWrite || injection == Injection::Cleanup) {
        if (!wrotePartial) {
            wrotePartial = true;
            return __real_write(descriptor, data, 1);
        }

        errno = ENOSPC;
        return -1;
    }
    return __real_write(descriptor, data, count);
}

extern "C" int __wrap_fsync(int descriptor)
{
    struct stat status{};
    if (::fstat(descriptor, &status) != 0)
        return -1;
    const bool directory = S_ISDIR(status.st_mode);
    steps.push_back(directory ? Step::DirectorySync : Step::FileSync);
    if (injection == Injection::InterruptSync) {
        injection = Injection::None;
        errno = EINTR;
        return -1;
    }
    if (injection == (directory ? Injection::DirectorySync : Injection::FileSync)) {
        errno = EIO;
        return -1;
    }
    return __real_fsync(descriptor);
}

extern "C" int __wrap_renameat(int from, const char* previous, int to, const char* next)
{
    if (injection == Injection::Publication) {
        errno = EACCES;
        return -1;
    }

    steps.push_back(Step::Rename);
    const auto status = __real_renameat(from, previous, to, next);
    if (status == 0 && injection == Injection::CancelAfterPublish)
        source->cancel();

    return status;
}

extern "C" int __wrap_unlinkat(int directory, const char* name, int flags)
{
    if (injection == Injection::Cleanup) {
        errno = EACCES;
        return -1;
    }
    return __real_unlinkat(directory, name, flags);
}

int main(int argc, char** argv)
{
    try {
        require(argc == 2, "expected an empty test directory");
        const fs::path root = argv[1];
        const auto destination = root / "result";
        const auto missing = root / "missing";
        const auto baselineDescriptors = countDescriptors();
        const std::array<std::uint8_t, 4> original{'p', 0, 'p', 255};
        const std::array<std::uint8_t, 4> replacement{'h', 't', 'm', 'l'};
        const std::string originalText(reinterpret_cast<const char*>(original.data()), original.size());

        require(writeFileBytesAtomic(destination.string(), original, 4, {}).is_success(), "exact-limit creation failed");
        require(contents(destination) == originalText, "binary output differed");
        require(writeFileBytesAtomic(missing.string(), {}, 0, {}).is_success(), "zero-limit creation failed");
        require(contents(missing).empty(), "zero-limit output contained data");
        fs::remove(missing);

        const auto oversized = writeFileBytesAtomic(destination.string(), replacement, 3, {});
        require(oversized.is_failure() && oversized.error() == "file.output_limit", "expected size limit failure");
        const auto negative = writeFileBytesAtomic(destination.string(), replacement, -1, {});
        require(negative.is_failure() && negative.error() == "file.invalid_limit", "negative limit was admitted");
        const auto aboveCeiling = writeFileBytesAtomic(destination.string(), replacement, maximumByteBufferBytes + 1, {});
        require(aboveCeiling.is_failure() && aboveCeiling.error() == "file.invalid_limit", "SDK ceiling was bypassed");
        const auto invalid = writeFileBytesAtomic(destination.string() + "/", replacement, 4, {});
        require(invalid.is_failure() && invalid.error() == "file.invalid_path", "trailing separator was admitted");
        require(contents(destination) == originalText && stagingFiles(root).empty(), "admission touched the output");
        require(steps == std::vector{Step::Rename, Step::Rename}, "ordinary writes requested durability");

        steps.clear();
        injection = Injection::FileSync;
        const auto rejected = writeFileBytesAtomic(destination.string(), replacement, 4, {}, FilePublication::Durable);
        require(rejected.is_failure() && rejected.error() == "file.sync_failed", "file sync error was lost");
        require(steps == std::vector{Step::FileSync}, "published despite failed staging sync");
        require(contents(destination) == originalText && stagingFiles(root).empty(), "failed sync changed destination");

        steps.clear();
        injection = Injection::DirectorySync;
        const auto uncertain = writeFileBytesAtomic(destination.string(), replacement, 4, {}, FilePublication::Durable);
        require(uncertain.is_failure() && uncertain.error() == "file.durability_unknown", "directory sync error was lost");
        const std::vector order{Step::FileSync, Step::Rename, Step::DirectorySync};
        require(steps == order && contents(destination) == "html", "uncertain publication was misreported");

        steps.clear();
        injection = Injection::InterruptSync;
        const auto retried = writeFileBytesAtomic(destination.string(), original, 4, {}, FilePublication::Durable);
        require(retried.is_success() && contents(destination) == originalText, "interrupted sync failed");
        require(steps == std::vector{Step::FileSync, Step::FileSync, Step::Rename, Step::DirectorySync},
                "interrupted sync did not retry in order");
        require(countDescriptors() == baselineDescriptors && stagingFiles(root).empty(), "durable write leaked resources");

        for (const auto failure : {Injection::PartialWrite, Injection::Publication}) {
            for (const auto& path : {destination, missing}) {
                injection = failure;
                wrotePartial = false;
                const auto result = writeFileBytesAtomic(path.string(), replacement, 4, {});
                injection = Injection::None;
                const auto expected = failure == Injection::PartialWrite ? "file.write_failed" : "file.publish_failed";
                require(result.is_failure() && result.error() == expected, "injected failure was lost");
                require(contents(destination) == originalText, "injected failure replaced existing output");
                require(!fs::exists(missing) && stagingFiles(root).empty(), "injected failure left files behind");
                require(countDescriptors() == baselineDescriptors, "injected failure leaked descriptors");
            }
        }

        CancellationSource before;
        before.cancel();
        const auto preCancelled = writeFileBytesAtomic(destination.string(), replacement, 4, before.token());
        require(preCancelled.is_cancelled() && preCancelled.error() == "file.cancelled", "pre-cancellation was lost");
        CancellationSource during;
        source = &during;
        injection = Injection::CancelDuringWrite;
        const auto interrupted = writeFileBytesAtomic(destination.string(), replacement, 4, during.token());
        injection = Injection::None;
        require(interrupted.is_cancelled() && interrupted.error() == "file.cancelled", "in-flight cancellation was lost");
        require(contents(destination) == originalText && stagingFiles(root).empty(), "cancellation touched the output");
        require(countDescriptors() == baselineDescriptors, "cancellation leaked descriptors");

        injection = Injection::Cleanup;
        wrotePartial = false;
        const auto orphan = writeFileBytesAtomic(destination.string(), replacement, 4, {});
        injection = Injection::None;
        require(orphan.is_failure() && orphan.error() == "file.cleanup_failed (file.write_failed)", "cleanup failure was lost");
        const auto leftovers = stagingFiles(root);
        require(leftovers.size() == 1 && contents(destination) == originalText, "cleanup failure changed final output");
        fs::remove(leftovers.front());

        CancellationSource after;
        source = &after;
        injection = Injection::CancelAfterPublish;
        steps.clear();
        const auto committed = writeFileBytesAtomic(destination.string(), replacement, 4, after.token(), FilePublication::Durable);
        require(steps == order, "late cancellation skipped directory sync");
        injection = Injection::None;
        require(committed.is_success() && after.token().is_cancelled(), "committed write was reported as cancelled");
        require(contents(destination) == "html" && stagingFiles(root).empty(), "replacement bytes differed");

        fs::create_symlink(destination.filename(), missing);
        require(writeFileBytesAtomic(missing.string(), original, 4, {}).is_success(), "symlink entry was not replaced");
        require(!fs::is_symlink(missing) && contents(missing) == originalText, "new entry retained a symlink");
        require(contents(destination) == "html", "publication followed the final symlink");
        require(countDescriptors() == baselineDescriptors, "publication leaked descriptors");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
