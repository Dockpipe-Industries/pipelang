// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "SharedReleaseFixture.h"
#include <pipelang/native_lease.hpp>

#include <cstdlib>
#include <cstdio>

struct ProofSlots {
    int primaryAcquires = 0;
    int secondaryAcquires = 0;
    int primaryReleases = 0;
    int secondaryReleases = 0;
    bool primaryHeld = false;
    bool secondaryHeld = false;
};

using SlotOwner = pipelang::native::NativeLeaseOwner<ProofSlots, &ProofAcquirePrimary, &ProofReleaseSlot>;
extern "C" int shared_release_start(pthread_t, SlotOwner::StartContext*, ProofSlots*, int) noexcept;
extern "C" int shared_release_frame(pthread_t, SlotOwner::FrameContext*, int) noexcept;
extern "C" int shared_release_conflict(pthread_t, SlotOwner::FrameContext*, int) noexcept;

namespace {
void require(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}
}

extern "C" int ProofAcquirePrimary(ProofSlots* owner, int slot)
{
    require(slot == 1 && !owner->primaryHeld, "invalid primary acquisition");
    owner->primaryHeld = true;
    ++owner->primaryAcquires;
    return 0;
}

extern "C" int ProofAcquireSecondary(ProofSlots* owner, int slot)
{
    require(slot == 2 && owner->primaryHeld && !owner->secondaryHeld, "invalid secondary acquisition");
    owner->secondaryHeld = true;
    ++owner->secondaryAcquires;
    return 0;
}

extern "C" void ProofReleaseSlot(ProofSlots* owner, int slot, bool flush, double amount)
{
    if (slot == 1) {
        require(!flush && amount == 0.5 && owner->primaryHeld && !owner->secondaryHeld, "invalid primary release");
        owner->primaryHeld = false;
        ++owner->primaryReleases;
    } else {
        require(slot == 2 && flush && amount == -1.25 && owner->primaryHeld && owner->secondaryHeld,
                "invalid secondary release or scalar arguments");
        owner->secondaryHeld = false;
        ++owner->secondaryReleases;
    }
}

int main()
{
    ProofSlots slots;
    SlotOwner owner;

    const auto mismatch = owner.start(shared_release_start, &slots, 2);
    require(mismatch.result.outcome == -2 && !mismatch.token && slots.primaryAcquires == 0 &&
            slots.primaryReleases == 0, "invalid key reached the acquisition");

    const auto start = owner.start(shared_release_start, &slots, 1);
    require(start.result.outcome == 0 && start.token && slots.primaryHeld, "start failed");

    const auto frame = owner.frame(*start.token, shared_release_frame, 2);
    require(frame.outcome == 0 && !frame.cleanupStatus && slots.primaryHeld && !slots.secondaryHeld &&
            slots.secondaryAcquires == 1 && slots.secondaryReleases == 1 && slots.primaryReleases == 0,
            "independent slot disrupted its lease");

    const auto conflict = owner.frame(*start.token, shared_release_conflict, 1);
    require(conflict.outcome == -2 && !conflict.cleanupStatus && !slots.primaryHeld && !slots.secondaryHeld &&
            slots.secondaryAcquires == 1 && slots.secondaryReleases == 1 && slots.primaryReleases == 1 &&
            owner.close(*start.token).outcome == SlotOwner::Stale,
            "overlapping slot reached its acquisition or released twice");

    std::puts("Shared release distinguishes independent keys and rejects mismatched or overlapping keys");
}
