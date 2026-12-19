// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryPairView.h"
#include <pipelang/native_lease.hpp>

#include <cassert>
#include <climits>

using Owner = pipelang::native::NativeLeaseOwner<PairOwner, &ChildAcquire, &ChildClose>;
extern "C" int direct_PairStart(pthread_t, Owner::StartContext*, int) noexcept;
extern "C" int direct_PairView(pthread_t, Owner::FrameContext*) noexcept;
extern "C" int direct_PairStop(pthread_t, Owner::FrameContext*, int) noexcept;

struct BoundResource {};
namespace {
BoundResource active;
unsigned closes = 0;
}

extern "C" int OpenView(const ViewBinding* binding, BoundResource** output)
{
    assert(binding->parent && binding->child == ULONG_MAX);
    assert(PairTrace() == 12);
    *output = &active;
    return 0;
}

extern "C" void CloseView(BoundResource* view)
{
    assert(view == &active && PairTrace() == 12);
    ++closes;
}

int main()
{
    Owner owner;
    const auto denied = owner.start(direct_PairStart, 2);
    assert(!denied.token && denied.result.outcome == 12 && PairTrace() == 124);
    const auto rollback = owner.start(direct_PairStart, 4);
    assert(!rollback.token && rollback.result.outcome == 14 && PairTrace() == 1234);
    const auto started = owner.start(direct_PairStart, 0);
    assert(started.token && started.result.outcome == 0);
    const auto token = *started.token;
    assert(owner.frame(token, direct_PairView).outcome == 0 && closes == 1);
    const auto closed = owner.frame(token, direct_PairStop, 0);
    assert(closed.cleanupStatus == -3 && closed.parentCleanupStatus == -5);
    assert(PairTrace() == 1234);
    assert(owner.frame(token, direct_PairView).outcome == Owner::Stale && closes == 1);
}
