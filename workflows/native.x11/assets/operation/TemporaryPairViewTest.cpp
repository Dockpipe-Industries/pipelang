// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryPairView.h"
#include <pipelang/native_transferable_pair.hpp>
#include <memory>
#include <thread>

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

using Transferable = pipelang::native::NativeTransferablePair<PairOwner, &ChildAcquire, &ChildClose>;

void verifyTransferredCleanup()
{
    Transferable pair;
    assert(!pair.borrow() && pair.close().outcome == Owner::Stale);
    const auto rollback = pair.start(direct_PairStart, 4);
    assert(rollback.outcome == 14 && rollback.cleanupStatus == -3 && rollback.parentCleanupStatus == -5);
    assert(!pair.borrow() && PairTrace() == 1234);
    const auto start = [&](pthread_t thread, Owner::StartContext* context, int mode) noexcept {
        assert(!pair.borrow() && pair.close().outcome == Owner::Busy);
        assert(pair.start(direct_PairStart, 0).outcome == Owner::Busy);
        return direct_PairStart(thread, context, mode);
    };
    assert(pair.start(start, 0).outcome == 0);
    const auto live = pair.borrow();
    assert(live && live->identifier == ULONG_MAX && PairUse(live->parent, live->identifier) == 42);
    assert(pair.childDestroyed(23).outcome == Owner::Stale && pair.borrow());
    std::thread finalizer([&] {
        assert(!pair.borrow());
        assert(pair.start(direct_PairStart, 0).outcome == Owner::WrongThread);
        assert(pair.childDestroyed(ULONG_MAX).outcome == Owner::WrongThread);
        const auto closed = pair.close();
        assert(closed.outcome == 0 && closed.cleanupStatus == -3 && closed.parentCleanupStatus == -5);
    });
    finalizer.join();
    assert(!pair.borrow() && pair.close().outcome == Owner::Stale);
    assert(pair.start(direct_PairStart, 0).outcome == Owner::Busy && PairTrace() == 1234);

    auto abandoned = std::make_unique<Transferable>();
    assert(abandoned->start(direct_PairStart, 9).outcome == 0);
    std::thread cleanup([owned = std::move(abandoned)]() mutable {
        owned.reset();
    });
    cleanup.join();
    assert(PairTrace() == 1234);
}

void verifyLostChild()
{
    Transferable pair;
    assert(pair.start(direct_PairStart, 10).outcome == 0);
    const auto live = pair.borrow();
    assert(live);
    PairDestroyChild(live->parent, live->identifier, 23);
    assert(pair.childDestroyed(live->identifier).outcome == 0);
    assert(!pair.borrow() && PairTrace() == 125);
    assert(pair.childDestroyed(live->identifier).outcome == Owner::Stale);
    std::thread finalizer([&] {
        const auto closed = pair.close();
        assert(closed.outcome == 0 && !closed.cleanupStatus && closed.parentCleanupStatus == -5);
    });
    finalizer.join();
    assert(PairTrace() == 1254);
}

int main()
{
    verifyTransferredCleanup();
    verifyLostChild();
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
