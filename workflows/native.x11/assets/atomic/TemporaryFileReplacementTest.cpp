// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/checked_operation.hpp>
#include <pipelang/native_lease.hpp>
#include <array>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <fcntl.h>
#include <iostream>
#include <iterator>
#include <limits.h>
#include <string>
#include <sys/stat.h>
#include <type_traits>
#include <unistd.h>
#include <vector>

static_assert(sizeof(int) == 4 && sizeof(long) == 8 && sizeof(std::size_t) == 8);
static_assert(std::is_same_v<std::size_t, unsigned long> && PATH_MAX == 4096);
using Owner = pipelang::native::NativeLeaseOwner<void, &::mkstemp, &::close>;
namespace checked = pipelang::native::checked;
extern "C" int file_open(pthread_t, Owner::StartContext *, checked::ByteView) noexcept;
extern "C" int file_write(pthread_t, Owner::FrameContext *, checked::ByteView) noexcept;
extern "C" int file_rename(pthread_t, Owner::FrameContext *, checked::ByteView) noexcept;
extern "C" int file_close(pthread_t, Owner::FrameContext *, int) noexcept;
extern "C" int file_remove(pthread_t, Owner::FrameContext *, int) noexcept;
extern "C" int file_sync(pthread_t, Owner::FrameContext *, int) noexcept;
extern "C" int file_end(pthread_t, Owner::FrameContext *, int) noexcept;
namespace {
checked::ByteView text(const std::string &value)
{
    return {value.c_str(), static_cast<unsigned int>(value.size() + 1)};
}
std::int32_t notCancelled(const void *)
{
    return 0;
}
struct Sample {
    pipelang::native::LeaseResult result;
    std::array<unsigned char, 4> bytes{};
    std::uint64_t size = 0;
    int nativeCode() const
    {
        assert(size == 4);
        int value = 0;
        std::memcpy(&value, bytes.data(), sizeof(value));
        return value;
    }
};
template<class Entry, class Argument>
Sample sample(Owner &owner, Owner::Token token, Entry entry, Argument argument)
{
    Sample result;
    checked::Request request{};
    request.request_size = sizeof(request);
    request.reply_size = sizeof(checked::Reply);
    request.output = result.bytes.data();
    request.output_capacity = result.bytes.size();
    request.cancelled = notCancelled;
    checked::Reply reply{PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
    {
        checked::OperationScope scope(&request, &reply);
        result.result = owner.frame(token, entry, argument);
        if (result.result.outcome < 0)
            reply.outcome = PIPELANG_DEPENDENCY_FAILURE_V1;
    }
    result.size = reply.size;
    return result;
}
std::vector<unsigned char> read(const std::filesystem::path &path)
{
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
void seed(const std::filesystem::path &path)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << "before";
}
std::filesystem::path temporary(const std::filesystem::path &directory)
{
    std::filesystem::path result;
    for (const auto &entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().filename().string().starts_with("target.tmp.")) {
            assert(result.empty());
            result = entry.path();
        }
    }
    assert(!result.empty());
    return result;
}
void noTemporary(const std::filesystem::path &directory)
{
    for (const auto &entry : std::filesystem::directory_iterator(directory))
        assert(!entry.path().filename().string().starts_with("target.tmp."));
}
Owner::Token acquire(Owner &owner, const std::filesystem::path &target)
{
    const std::string pattern = target.string() + ".tmp.XXXXXX";
    const auto started = owner.start(file_open, text(pattern));
    assert(started.token && started.result.outcome == 0 && owner.identifier(*started.token));
    return *started.token;
}
void writePayload(Owner &owner, Owner::Token token, const std::vector<unsigned char> &bytes)
{
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const checked::ByteView view{bytes.data() + offset, static_cast<unsigned int>(bytes.size() - offset)};
        const auto sent = sample(owner, token, file_write, view);
        assert(sent.result.outcome > 0 && sent.nativeCode() == 0);
        assert(static_cast<std::size_t>(sent.result.outcome) <= bytes.size() - offset);
        offset += static_cast<std::size_t>(sent.result.outcome);
    }
}
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    const std::filesystem::path directory(argv[1]);
    assert(directory.is_absolute() && std::filesystem::is_empty(directory));
    const auto target = directory / "target";
    const std::vector<unsigned char> before{'b', 'e', 'f', 'o', 'r', 'e'};
    std::vector<unsigned char> bytes(65536);
    for (std::size_t index = 0; index < bytes.size(); ++index)
        bytes[index] = static_cast<unsigned char>((index * 37 + 19) % 256);
    seed(target);
    Owner owner;
    auto token = acquire(owner, target);
    const auto initialName = temporary(directory);
    struct stat attributes{};
    assert(stat(initialName.c_str(), &attributes) == 0 && (attributes.st_mode & 0777) == 0600);
    const auto premature = sample(owner, token, file_rename, text(target.string()));
    assert(premature.result.outcome == 8 && owner.active(token) && read(target) == before);
    writePayload(owner, token, bytes);
    assert(read(target) == before);
    const auto synced = sample(owner, token, file_sync, 0);
    assert(synced.result.outcome == 0 && synced.nativeCode() == 0);
    const int descriptor = static_cast<int>(*owner.identifier(token));
    const auto closed = sample(owner, token, file_close, 0);
    assert(closed.result.outcome == 0 && closed.nativeCode() == 0 && owner.active(token) && !owner.identifier(token));
    errno = 0;
    assert(fcntl(descriptor, F_GETFD) == -1 && errno == EBADF && std::filesystem::exists(initialName));
    const auto renamed = sample(owner, token, file_rename, text(target.string()));
    assert(renamed.result.outcome == 0 && renamed.nativeCode() == 0 && !owner.active(token));
    assert(read(target) == bytes && !std::filesystem::exists(initialName));
    assert(owner.close(token).outcome == Owner::Stale);
    noTemporary(directory);

    seed(target);
    token = acquire(owner, target);
    writePayload(owner, token, bytes);
    assert(sample(owner, token, file_close, 0).result.outcome == 0);
    const auto refused = sample(owner, token, file_rename, text((directory / "missing" / "target").string()));
    assert(refused.result.outcome == 1 && refused.nativeCode() == ENOENT && owner.active(token));
    assert(read(target) == before);
    const auto removed = sample(owner, token, file_remove, 0);
    assert(removed.result.outcome == 0 && removed.nativeCode() == 0 && !owner.active(token));
    noTemporary(directory);

    token = acquire(owner, target);
    const int failedDescriptor = static_cast<int>(*owner.identifier(token));
    assert(::close(failedDescriptor) == 0);
    const auto failedClose = sample(owner, token, file_close, 0);
    assert(failedClose.result.outcome == 1 && failedClose.nativeCode() == EBADF && owner.active(token));
    const int reused = ::open(target.c_str(), O_RDONLY);
    assert(reused == failedDescriptor);
    assert(sample(owner, token, file_remove, 0).result.outcome == 0);
    assert(fcntl(reused, F_GETFD) >= 0 && ::close(reused) == 0);
    noTemporary(directory);

    token = acquire(owner, target);
    const auto lostName = temporary(directory);
    assert(sample(owner, token, file_close, 0).result.outcome == 0);
    assert(::unlink(lostName.c_str()) == 0);
    const auto failedRemove = sample(owner, token, file_remove, 0);
    assert(failedRemove.result.outcome == 1 && failedRemove.nativeCode() == ENOENT && !owner.active(token));
    noTemporary(directory);

    token = acquire(owner, target);
    assert(sample(owner, token, file_close, 0).result.outcome == 0);
    const auto rolledBack = owner.frame(token, file_end, 0);
    assert(rolledBack.outcome == 0 && !rolledBack.cleanupStatus && rolledBack.parentCleanupStatus == 0);
    noTemporary(directory);
    assert(read(target) == before);

    token = acquire(owner, target);
    writePayload(owner, token, bytes);
    assert(sample(owner, token, file_close, 0).result.outcome == 0);
    const std::array<unsigned char, 5> malformed{'x', 0, 'y', 'z', 0};
    const auto invalid = sample(owner, token, file_rename, checked::ByteView{malformed.data(), malformed.size()});
    assert(invalid.result.outcome == -2 && !owner.active(token) && read(target) == before);
    noTemporary(directory);
    std::cout << "Real file replacement preserves old bytes until commit, one-time releases and native errno.\n";
}
