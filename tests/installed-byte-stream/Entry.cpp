// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CheckingSink.hpp"
#include "PatternSource.hpp"

#include <pipelang/model/regular_file_byte_source.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <latch>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using namespace pipelang::model;
using namespace std::chrono_literals;

constexpr std::size_t chunkBytes = 8192;
constexpr std::size_t bodyBytes = 10 * 1024 * 1024;
static_assert(maximumByteBufferBytes == 1024 * 1024);

void require(bool condition, std::string_view message)
{
    if (!condition)
        throw std::runtime_error(std::string(message));
}

ByteStreamContext context()
{
    return {ByteStreamContext::Clock::now() + 5s, {}};
}

void verifyLargeTransfer()
{
    PatternSource source(bodyBytes);
    CheckingSink sink;
    source.blockOnce = true;
    sink.initialBlocks = 3;
    sink.onWrite = [&](std::size_t written) {
        if (written < 4079)
            require(source.calls == 2, "source advanced before the first chunk drained");
    };
    const auto receipt = transferBytes(source, sink, {chunkBytes, bodyBytes}, context());
    require(receipt.status.is_success() && receipt.bytesWritten == bodyBytes, "exact 10 MiB transfer");
    require(sink.bytesWritten == bodyBytes, "independent sink byte count");
    require(source.calls > 2500 && sink.calls > 13000, "repeated partial reads and writes");
    require(source.largestOffer == chunkBytes && sink.blocked == 3, "bounded offers and backpressure");
    require(source.close().is_success() && source.close().is_success() && source.closes == 1, "source close");
    require(sink.close().is_success() && sink.close().is_success() && sink.closes == 1, "sink close");
    std::cout << "verified " << sink.bytesWritten << " bytes, " << source.calls << " reads, "
              << sink.calls << " writes, " << source.largestOffer << " byte maximum buffer\n";
}

void verifyLimits()
{
    PatternSource over(bodyBytes + 1);
    CheckingSink sink;
    const auto rejected = transferBytes(over, sink, {chunkBytes, bodyBytes}, context());
    require(rejected.status.is_failure() && rejected.status.error() == ByteStreamError::InputLimit &&
            rejected.bytesWritten == bodyBytes && sink.bytesWritten == bodyBytes, "exact limit plus one");

    PatternSource empty(0);
    CheckingSink unused;
    require(transferBytes(empty, unused, {chunkBytes, 0}, context()).status.is_success() && unused.calls == 0,
            "empty source and zero total");
    PatternSource nonempty(1);
    const auto nonemptyResult = transferBytes(nonempty, unused, {chunkBytes, 0}, context());
    require(nonemptyResult.status.error() == ByteStreamError::InputLimit && unused.calls == 0,
            "one byte over a zero limit");
    for (const auto invalid : {std::size_t{0}, maximumByteBufferBytes + 1}) {
        const auto result = transferBytes(empty, unused, {invalid, 100}, context());
        require(result.status.error() == ByteStreamError::InvalidLimits && empty.calls == 1, "invalid chunk limits");
    }
}

void verifyDeadline()
{
    PatternSource source(10000);
    CheckingSink sink;
    const ByteStreamContext expired{ByteStreamContext::Clock::now(), {}};
    const auto refused = transferBytes(source, sink, {chunkBytes, 10000}, expired);
    require(refused.status.error() == ByteStreamError::TimedOut && source.calls == 0 && sink.calls == 0, "pre-expiry");
    sink.blockAfterPrefix = true;
    const auto start = ByteStreamContext::Clock::now();
    const ByteStreamContext deadline{start + 80ms, {}};
    const auto result = transferBytes(source, sink, {chunkBytes, 10000}, deadline);
    const auto elapsed = ByteStreamContext::Clock::now() - start;
    require(result.status.error() == ByteStreamError::TimedOut && result.bytesWritten == 773 &&
            source.calls == 1 && sink.blocked > 0 && elapsed >= 80ms && elapsed < 1s, "deadline under backpressure");
}

void verifyCancellation()
{
    PatternSource source(10000);
    CheckingSink sink;
    CancellationSource cancellation;
    sink.blockAfterPrefix = true;
    std::latch backpressured(1);
    sink.onWrite = [&](std::size_t written) {
        if (written != 0 && sink.blocked == 0)
            backpressured.count_down();
    };
    // A finite wait path lets the test report a regression if the sink was never called.
    std::jthread canceller([&](std::stop_token stop) {
        while (!stop.stop_requested() && !backpressured.try_wait())
            std::this_thread::sleep_for(1ms);
        cancellation.cancel();
    });

    const auto start = ByteStreamContext::Clock::now();
    const ByteStreamContext active{start + 2s, cancellation.token()};
    const auto result = transferBytes(source, sink, {chunkBytes, 10000}, active);
    const auto elapsed = ByteStreamContext::Clock::now() - start;
    require(result.status.is_cancelled() && result.status.error() == ByteStreamError::Cancelled &&
            result.bytesWritten == 773 && source.calls == 1 && sink.blocked >= 1 && elapsed < 1s,
            "live cancellation stops reading and writing");
    const auto calls = sink.calls;
    require(transferBytes(source, sink, {chunkBytes, 10000}, active).status.is_cancelled() &&
            source.calls == 1 && sink.calls == calls, "cancelled context refuses further I/O");
    require(source.close().is_success() && sink.close().is_success(), "cancelled endpoints close");
    require(source.closes == 1 && sink.closes == 1, "cancelled endpoints release once");

    PatternSource fresh(17);
    CheckingSink freshSink;
    require(transferBytes(fresh, freshSink, {chunkBytes, 17}, context()).status.is_success(), "fresh transfer");
}

void verifyFailures()
{
    PatternSource source(10000);
    CheckingSink sink;
    sink.failAfterPrefix = true;
    sink.failClose = true;
    const auto failed = transferBytes(source, sink, {chunkBytes, 10000}, context());
    require(failed.status.error() == ByteStreamError::WriteFailed && failed.bytesWritten == 773 &&
            source.calls == 1, "sink failure preserves committed prefix");
    const auto cleanup = sink.close();
    require(cleanup.error() == ByteStreamError::CloseFailed && sink.close().is_success() && sink.closes == 1,
            "separate close failure is reported once");
    require(source.close().is_success(), "source closes after sink failure");
    require(transferBytes(source, sink, {chunkBytes, 10000}, context()).status.error() == ByteStreamError::Closed,
            "closed source refuses reuse");

    PatternSource broken(100);
    broken.fail = true;
    CheckingSink fresh;
    const auto read = transferBytes(broken, fresh, {chunkBytes, 100}, context());
    require(read.status.error() == ByteStreamError::ReadFailed && read.bytesWritten == 0 && fresh.calls == 0,
            "source failure leaves sink untouched");
    broken.fail = false;
    fresh.invalidProgress = true;
    const auto invalid = transferBytes(broken, fresh, {chunkBytes, 100}, context());
    require(invalid.status.error() == ByteStreamError::InvalidProgress && invalid.bytesWritten == 0,
            "zero successful writes fail instead of spinning");
}

std::size_t descriptors()
{
#ifdef _WIN32
    DWORD count = 0;
    require(GetProcessHandleCount(GetCurrentProcess(), &count), "count process handles");
    return count;
#else
#ifdef __APPLE__
    const std::filesystem::directory_iterator begin("/dev/fd");
#else
    const std::filesystem::directory_iterator begin("/proc/self/fd");
#endif
    return static_cast<std::size_t>(std::distance(begin, std::filesystem::directory_iterator{}));
#endif
}

std::string utf8Path(const std::filesystem::path& path)
{
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}

void verifyFile(const std::filesystem::path& directory, const std::filesystem::path& link)
{
    const auto asset = directory / u8"asset-\u00e9.bin";
    constexpr auto assetBytes = maximumByteBufferBytes + 1;
    {
        std::ofstream file(asset, std::ios::binary);
        require(file.is_open(), "create binary asset");
        for (std::size_t position = 0; position < assetBytes; ++position)
            file.put(static_cast<char>((position >> 4) ^ (position * 37)));
        file.close();
        require(static_cast<bool>(file), "write binary asset");
    }

    const auto baseline = descriptors();
    const auto active = context();
    RegularFileByteSource unopened;
    const std::string oversizedPath(maximumStringBytes + 1, 'a');
    require(unopened.open(oversizedPath, active).error() == ByteStreamError::InvalidPath, "bounded path admission");
    {
        RegularFileByteSource file;
        require(file.open(utf8Path(link), active).error() == ByteStreamError::OpenFailed, "final symlink refused");
        require(file.open(utf8Path(directory), active).error() == ByteStreamError::NotRegular, "non-regular input refused");
        require(descriptors() == baseline, "failed opens release provisional descriptor");
        require(file.open(utf8Path(asset), active).is_success() && descriptors() == baseline + 1, "file owns descriptor");
        require(file.open(utf8Path(asset), active).error() == ByteStreamError::AlreadyOpen, "active file is single-owner");
        CancellationSource cancellation;
        cancellation.cancel();
        const ByteStreamContext cancelled{active.deadline, cancellation.token()};
        std::uint8_t probe = 0;
        require(file.readSome(std::span(&probe, 1), cancelled).is_cancelled(),
                "cancelled read leaves the first byte available");
        CheckingSink sink;
        const auto result = transferBytes(file, sink, {chunkBytes, assetBytes}, active);
        require(result.status.is_success() && sink.bytesWritten == assetBytes, "file beyond scalar ceiling");

        std::uint8_t byte = 0;
        require(file.readSome(std::span(&byte, 1), active).value().step == ByteStreamStep::End, "stable EOF");
        require(file.close().is_success() && file.close().is_success(), "idempotent file close");
        require(file.readSome(std::span(&byte, 1), active).error() == ByteStreamError::Closed, "read after close");
        require(descriptors() == baseline, "explicit close releases descriptor");
        require(file.open(utf8Path(asset), active).is_success(), "reopen is a new lifetime");
    }
    require(descriptors() == baseline, "scope exit releases descriptor");
}

}

int main(int argc, char** argv)
{
    try {
#ifdef _WIN32
        require(argc == 3, "expected a fresh directory and junction");
        const std::filesystem::path link(argv[2]);
#else
        require(argc == 2, "expected a fresh absolute fixture directory");
        const auto link = std::filesystem::path(argv[1]) / "asset-link";
#endif
        const std::filesystem::path directory(argv[1]);
        require(std::filesystem::create_directory(directory), "fixture directory already exists");
        verifyLargeTransfer();
        verifyLimits();
        verifyDeadline();
        verifyCancellation();
        verifyFailures();
#ifndef _WIN32
        std::filesystem::create_symlink(directory / u8"asset-\u00e9.bin", link);
#endif
        verifyFile(directory, link);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
