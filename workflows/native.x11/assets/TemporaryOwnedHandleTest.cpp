// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryOwnedHandle.h"

#include <cstdlib>
#include <thread>
#include <pipelang/native_lease.hpp>
#include <pthread.h>

extern "C" int checked_owned_handle(pthread_t, int) noexcept;

struct ProofHandle {
    int mode;
};

namespace {
ProofHandle slot{};
bool live = false;
bool locked = false;
int closes = 0;
int leftSamples = 0;
int rightSamples = 0;

void verify(int mode, int expected, int expectedCloses)
{
    closes = 0;
    const int result = checked_owned_handle(pthread_self(), mode);
    if (result != expected || closes != expectedCloses || live)
        std::abort();
}
}

extern "C" void ProofLock()
{
    if (locked || !live)
        std::abort();
    leftSamples = 0;
    rightSamples = 0;
    locked = true;
}

extern "C" void ProofUnlock()
{
    if (!locked || !live)
        std::abort();
    locked = false;
}

extern "C" ProofHandle* ProofOpen(int mode)
{
    if (live)
        std::abort();
    if (mode == 3)
        return nullptr;
    live = true;
    slot.mode = mode;
    return &slot;
}

extern "C" int ProofRead(ProofHandle* handle)
{
    if (!live || handle != &slot)
        std::abort();
    return 11;
}

extern "C" int ProofClose(ProofHandle* handle)
{
    if (locked || !live || handle != &slot)
        std::abort();
    ++closes;
    live = false;
    if (handle->mode == 4)
        return 1;
    return 0;
}

using HandleOwner = pipelang::native::NativeLeaseOwner<ProofHandle, &ProofOpen, &ProofClose>;
extern "C" int owned_start(pthread_t, HandleOwner::StartContext*, int) noexcept;
extern "C" int owned_frame(pthread_t, HandleOwner::FrameContext*, int) noexcept;

static void verifyRollback(int mode, int expected, int expectedCloses)
{
    closes = 0;
    HandleOwner owner;
    const auto start = owner.start(owned_start, mode);
    if (start.token || start.result.outcome != expected || live || closes != expectedCloses)
        std::abort();
    if (start.result.cleanupStatus.has_value() != (expectedCloses != 0))
        std::abort();
}

static void verifyLease()
{
    closes = 0;
    HandleOwner owner;
    const auto start = owner.start(owned_start, 4);
    if (!start.token || start.result.outcome != 0 || !live)
        std::abort();
    if (owner.start(owned_start, 0).result.outcome != HandleOwner::Busy)
        std::abort();
    std::thread other([&] {
        if (owner.frame(*start.token, owned_frame, 1).outcome != HandleOwner::WrongThread)
            std::abort();
    });
    other.join();
    for (int frame = 0; frame < 65536; ++frame) {
        const auto read = owner.frame(*start.token, owned_frame, 0);
        if (leftSamples != 1 || rightSamples != 1)
            std::abort();
        if (locked || read.outcome != 11 || read.cleanupStatus || closes != 0)
            std::abort();
    }
    const auto end = owner.frame(*start.token, owned_frame, 1);
    if (end.outcome != 11 || end.cleanupStatus != 1 || live || closes != 1)
        std::abort();

    const auto next = owner.start(owned_start, 0);
    if (!next.token || owner.close(*start.token).outcome != HandleOwner::Stale)
        std::abort();
    const auto exhausted = owner.frame(*next.token, owned_frame, 2);
    if (exhausted.outcome != -3 || exhausted.cleanupStatus != 0 || live || closes != 2)
        std::abort();
    if (owner.close(*next.token).outcome != HandleOwner::Stale || closes != 2)
        std::abort();
}

int main()
{
    verify(0, 11, 1);
    verify(1, 23, 1);
    verify(2, -3, 1);
    verify(3, 17, 0);
    verify(4, 31, 1);
    verifyRollback(1, 23, 1);
    verifyRollback(2, -3, 1);
    verifyRollback(3, 17, 0);
    verifyLease();
    for (int mode : {3, 4, 5, 6, 7, 8}) {
        closes = 0;
        HandleOwner owner;
        const auto start = owner.start(owned_start, 0);
        if (!start.token)
            std::abort();
        const auto invalid = owner.frame(*start.token, owned_frame, mode);
        if (invalid.outcome != -2 || invalid.cleanupStatus != 0 || live || closes != 1)
            std::abort();
    }
}

extern "C" ProofState ProofConnected(ProofHandle* handle)
{
    if (!locked || !live || handle != &slot)
        std::abort();
    return ProofOnline;
}

extern "C" short ProofSample(ProofHandle* handle, ProofChannel channel)
{
    if (!locked || !live || handle != &slot)
        std::abort();
    if (channel == ProofLeft) {
        ++leftSamples;
        return -32768;
    }
    if (channel == ProofRight) {
        ++rightSamples;
        return 32767;
    }
    std::abort();
}
