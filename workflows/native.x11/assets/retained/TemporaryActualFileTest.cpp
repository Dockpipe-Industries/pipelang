// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/checked_operation.hpp>
#include <pipelang/native_lease.hpp>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using Owner = pipelang::native::NativeLeaseOwner<void, &::mkstemp, &::close>;
namespace checked = pipelang::native::checked;
extern "C" int actual_file_start(pthread_t, Owner::StartContext *, checked::ByteView) noexcept;
extern "C" int actual_file_frame(pthread_t, Owner::FrameContext *, int) noexcept;
namespace {
checked::ByteView text(const std::string &value)
{
    return {value.c_str(), static_cast<unsigned int>(value.size() + 1)};
}
std::int32_t cancelled(const void *)
{
    return 1;
}
bool closed(int descriptor)
{
    errno = 0;
    return fcntl(descriptor, F_GETFD) == -1 && errno == EBADF;
}
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    const std::filesystem::path directory(argv[1]);
    assert(directory.is_absolute() && std::filesystem::is_empty(directory));
    const std::string pattern = (directory / "owned-XXXXXX").string();
    Owner owner;
    const auto started = owner.start(actual_file_start, text(pattern));
    assert(started.token && owner.identifier(*started.token));
    const int descriptor = static_cast<int>(*owner.identifier(*started.token));
    const auto entry = std::filesystem::directory_iterator(directory)->path();
    struct stat metadata{};
    assert(stat(entry.c_str(), &metadata) == 0 && (metadata.st_mode & 0777) == 0600);
    assert(entry.filename() != "owned-XXXXXX");
    const auto ended = owner.frame(*started.token, actual_file_frame, 0);
    assert(ended.outcome == 0 && ended.cleanupStatus == 0 && ended.parentCleanupStatus == 0);
    assert(closed(descriptor) && std::filesystem::is_empty(directory));
    assert(owner.close(*started.token).outcome == Owner::Stale);
    checked::Request request{};
    request.request_size = sizeof(request);
    request.reply_size = sizeof(checked::Reply);
    request.cancelled = cancelled;
    checked::Reply reply{PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
    {
        checked::OperationScope operation(&request, &reply);
        const auto rollback = owner.start(actual_file_start, text(pattern));
        assert(!rollback.token && rollback.result.outcome == 19 && rollback.result.cleanupStatus == 0);
        assert(rollback.result.parentCleanupStatus == 0 && std::filesystem::is_empty(directory));
    }
    const auto failedClose = owner.start(actual_file_start, text(pattern));
    assert(failedClose.token && owner.identifier(*failedClose.token));
    const int faultDescriptor = static_cast<int>(*owner.identifier(*failedClose.token));
    assert(::close(faultDescriptor) == 0);
    const auto failedCleanup = owner.close(*failedClose.token);
    assert(failedCleanup.cleanupStatus == -1 && failedCleanup.parentCleanupStatus == 0);
    assert(std::filesystem::is_empty(directory));
    const int savedInput = dup(STDIN_FILENO);
    if (savedInput >= 0)
        assert(::close(STDIN_FILENO) == 0);
    const auto zero = owner.start(actual_file_start, text(pattern));
    assert(zero.token && owner.identifier(*zero.token) == 0);
    const auto zeroClosed = owner.close(*zero.token);
    assert(zeroClosed.cleanupStatus == 0 && zeroClosed.parentCleanupStatus == 0 && closed(0));
    if (savedInput >= 0) {
        assert(dup2(savedInput, STDIN_FILENO) == STDIN_FILENO);
        assert(::close(savedInput) == 0);
    }
    assert(std::filesystem::is_empty(directory));
    std::cout << "Real mkstemp retains its mutated name, rolls back cancellation, closes descriptor zero and unlinks once.\n";
}
