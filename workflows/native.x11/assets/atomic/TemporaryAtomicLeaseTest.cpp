// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryAtomicLease.h"
#include <pipelang/checked_operation.hpp>
#include <pipelang/native_lease.hpp>
#include <array>
#include <cassert>
#include <cerrno>
#include <climits>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using Owner = pipelang::native::NativeLeaseOwner<void, &AtomicAcquire, &AtomicClose>;
namespace checked = pipelang::native::checked;
extern "C" int atomic_start(pthread_t, Owner::StartContext *, checked::ByteView) noexcept;
extern "C" int atomic_frame(pthread_t, Owner::FrameContext *, int) noexcept;
extern "C" int atomic_size(pthread_t, Owner::FrameContext *, checked::ByteView) noexcept;
extern "C" int atomic_unsigned_long(pthread_t, unsigned int, unsigned long *) noexcept;
extern "C" int atomic_signed_int(pthread_t, long, int *) noexcept;
namespace {
bool open = false;
bool committed = false;
char *retained = nullptr;
int mode = 0;
int names = 0;
int observations = 0;
const void *expectedBytes = nullptr;
unsigned long expectedSize = 0;
bool malformedCount = false;
std::vector<int> calls;
std::vector<std::pair<int, int>> statuses;

checked::ByteView text(const char *value)
{
    return {value, static_cast<unsigned int>(std::strlen(value) + 1)};
}
void reset()
{
    assert(!open && (!retained || committed));
    retained = nullptr;
    committed = false;
    calls.clear();
    statuses.clear();
    names = 0;
    observations = 0;
    malformedCount = false;
}
Owner::Token start(Owner &owner, const char *name = "normal")
{
    const auto started = owner.start(atomic_start, text(name));
    assert(started.result.outcome == 0 && started.token && owner.identifier(*started.token) == 0);
    return *started.token;
}
}
extern "C" int AtomicAcquire(char *name)
{
    assert(!open && !retained);
    const std::string input(name);
    mode = 0;
    if (input == "closefail")
        mode = 1;
    else if (input == "removefail")
        mode = 2;
    else if (input == "bothfail")
        mode = 3;
    std::memcpy(name, "owned-name", 11);
    retained = name;
    open = true;
    calls.push_back(1);
    return 0;
}
extern "C" int AtomicClose(int handle)
{
    assert(handle == 0 && open && retained && std::strcmp(retained, "owned-name") == 0);
    calls.push_back(2);
    open = false;
    if (mode == 1 || mode == 3) {
        errno = EIO;
        return -7;
    }
    return 0;
}
extern "C" int AtomicRemove(const char *name)
{
    assert(!open && name == retained && std::strcmp(name, "owned-name") == 0 && !committed);
    calls.push_back(3);
    retained = nullptr;
    if (mode == 2 || mode == 3) {
        errno = EACCES;
        return 9;
    }
    return 0;
}
extern "C" int AtomicNameLength(const char *name)
{
    assert(name == retained && std::strcmp(name, "owned-name") == 0);
    ++names;
    return static_cast<int>(std::strlen(name));
}
extern "C" int AtomicObserve(int handle)
{
    assert(handle == 0 && open);
    ++observations;
    return 23;
}
extern "C" void AtomicCaptureStatus(int status, int nativeCode)
{
    statuses.emplace_back(status, nativeCode);
}
extern "C" long AtomicWrite(int handle, const void *bytes, unsigned long size)
{
    assert(handle == 0 && open && bytes == expectedBytes && size == expectedSize);
    calls.push_back(4);
    return malformedCount ? LONG_MAX : static_cast<long>(size);
}
int main()
{
    const auto thread = pthread_self();
    for (unsigned int input : {0u, 1u, UINT_MAX}) {
        unsigned long observed = 17;
        assert(atomic_unsigned_long(thread, input, &observed) == 0 && observed == input);
    }
    for (long input : {static_cast<long>(INT_MIN), -1L, 0L, static_cast<long>(INT_MAX)}) {
        int observed = 17;
        assert(atomic_signed_int(thread, input, &observed) == 0 && observed == input);
    }
    for (long input : {LONG_MIN, static_cast<long>(INT_MIN) - 1, static_cast<long>(INT_MAX) + 1, LONG_MAX}) {
        int observed = 17;
        assert(atomic_signed_int(thread, input, &observed) == -2 && observed == 17);
    }
    for (const char *scenario : {"normal", "closefail", "removefail", "bothfail"}) {
        reset();
        Owner owner;
        const auto token = start(owner, scenario);
        assert(owner.frame(token, atomic_frame, 2).outcome == 10 && names == 1);
        assert(owner.frame(token, atomic_frame, 7).outcome == 23 && observations == 1);
        assert(owner.frame(token, atomic_frame, 1).outcome == 0 && owner.active(token) && !owner.identifier(token));
        assert(statuses.back() == std::pair(mode == 1 || mode == 3 ? -7 : 0, mode == 1 || mode == 3 ? EIO : 0));
        assert(owner.frame(token, atomic_frame, 5).outcome == 11);
        assert(owner.frame(token, atomic_frame, 6).outcome == 12);
        assert(owner.frame(token, atomic_frame, 2).outcome == 10 && names == 2);
        assert(owner.frame(token, atomic_frame, 3).outcome == 0);
        assert(statuses.back() == std::pair(mode == 2 || mode == 3 ? 9 : 0, mode == 2 || mode == 3 ? EACCES : 0));
        const auto ended = owner.frame(token, atomic_frame, 0);
        assert(ended.outcome == 0 && !ended.cleanupStatus && !ended.parentCleanupStatus);
        assert(calls == std::vector<int>({1, 2, 3}));
    }
    for (int invalid : {3, 4}) {
        reset();
        Owner owner;
        const auto token = start(owner);
        assert(owner.frame(token, atomic_frame, invalid).outcome == -2 && !owner.active(token));
        assert(calls == std::vector<int>({1, 2, 3}));
    }
    for (int invalid : {1, 7}) {
        reset();
        Owner owner;
        const auto token = start(owner);
        assert(owner.frame(token, atomic_frame, 1).outcome == 0);
        assert(owner.frame(token, atomic_frame, invalid).outcome == -2 && observations == 0);
        assert(calls == std::vector<int>({1, 2, 3}));
    }
    reset();
    {
        Owner owner;
        const auto token = start(owner);
        assert(owner.frame(token, atomic_frame, 1).outcome == 0);
        committed = true;
        assert(owner.frame(token, atomic_frame, 4).outcome == 0);
        assert(owner.frame(token, atomic_frame, 6).outcome == 13);
        assert(owner.frame(token, atomic_frame, 2).outcome == -2 && names == 0);
        assert(calls == std::vector<int>({1, 2}));
    }
    reset();
    {
        Owner owner;
        const auto token = start(owner);
        int foreign = 0;
        std::jthread worker([&] { foreign = owner.frame(token, atomic_frame, 1).outcome; });
        worker.join();
        assert(foreign == Owner::WrongThread && calls == std::vector<int>{1});
        std::vector<unsigned char> input(1048576, 0x81);
        expectedBytes = input.data();
        expectedSize = input.size();
        const checked::ByteView view{input.data(), static_cast<unsigned int>(input.size())};
        assert(owner.frame(token, atomic_size, view).outcome == 1048576);
        assert(input.front() == 0x81 && input.back() == 0x81);
        malformedCount = true;
        assert(owner.frame(token, atomic_size, view).outcome == -2 && !owner.active(token));
        assert(calls == std::vector<int>({1, 4, 4, 2, 3}));
    }
    std::cout << "Phased ownership preserves names, release errno, explicit commit and exact POSIX byte counts.\n";
}
