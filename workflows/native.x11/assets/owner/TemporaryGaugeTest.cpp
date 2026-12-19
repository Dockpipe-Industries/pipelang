// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryGauge.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <thread>

namespace {

void expectReading(const meter::Gauge& gauge, std::uint64_t revision, bool active)
{
    const auto reply = gauge.snapshot();
    assert(reply.succeeded());
    assert(reply.error().empty());
    assert(reply.value().revision == revision);
    assert(reply.value().active == active);
}

}

int main()
{
    meter::Gauge shared;
    const auto initialRevision = shared.revision(true);
    assert(initialRevision.succeeded() && initialRevision.value() == 7);
    const auto absentRevision = shared.revision(false);
    assert(absentRevision.succeeded() && !absentRevision.value());
    const auto changed = shared.exchange(true, false, true);
    assert(changed.succeeded() && !changed.value());
    expectReading(shared, 1, true);
    const auto cancelled = shared.update(false, true, true);
    assert(!cancelled.succeeded() && cancelled.cancelled() && cancelled.error() == "exchange cancelled");
    const auto failed = shared.update(false, false, false);
    assert(!failed.succeeded() && !failed.cancelled() && failed.error() == "exchange unavailable");
    const auto typedCancellation = shared.exchange(false, true, true);
    assert(typedCancellation.cancelled() && typedCancellation.error() == cancelled.error());
    const auto typedFailure = shared.exchange(false, false, false);
    assert(!typedFailure.succeeded() && !typedFailure.cancelled() && typedFailure.error() == failed.error());
    expectReading(shared, 1, true);
    assert(shared.update(false, false, true).succeeded());
    expectReading(shared, 2, false);
    assert(shared.update(true, false, true).succeeded());
    const auto previous = shared.exchange(false, false, true);
    assert(previous.succeeded() && previous.value());
    expectReading(shared, 4, false);

    meter::Gauge optional;
    assert(optional.clear().succeeded());
    assert(optional.set(true).succeeded());
    const auto active = optional.clearRevision();
    assert(active.succeeded() && active.value() == 2);
    assert(optional.set(true).succeeded());
    assert(optional.clear().succeeded());
    expectReading(optional, 5, false);
    const auto empty = optional.clearRevision();
    assert(empty.succeeded() && !empty.value().has_value());
    expectReading(optional, 6, false);

    meter::Gauge first;
    meter::Gauge second;
    expectReading(first, 0, false);
    expectReading(second, 0, false);

    const auto enabled = first.set(true);
    assert(enabled.succeeded() && enabled.error().empty());
    expectReading(first, 1, true);
    expectReading(second, 0, false);

    const auto retained = first.snapshot();
    assert(retained.succeeded());
    assert(first.set(false).succeeded());
    expectReading(first, 2, false);
    assert(retained.value().revision == 1 && retained.value().active);

    // Rejected cross-thread reads and writes must leave both instances unchanged.
    std::thread worker([&] {
        const auto rejected = shared.update(true, false, true);
        assert(!rejected.succeeded() && !rejected.cancelled() && rejected.error() == "wrong owner");
        const auto read = first.snapshot();
        assert(!read.succeeded() && read.error() == "wrong owner");
        const auto write = first.set(true);
        assert(!write.succeeded() && write.error() == "wrong owner");
        const auto independentRead = second.snapshot();
        assert(!independentRead.succeeded() && independentRead.error() == "wrong owner");
        const auto independentWrite = second.set(true);
        assert(!independentWrite.succeeded() && independentWrite.error() == "wrong owner");
    });
    worker.join();
    expectReading(shared, 4, false);
    expectReading(first, 2, false);
    expectReading(second, 0, false);

    assert(second.set(true).succeeded());
    assert(second.set(false).succeeded());
    assert(second.set(true).succeeded());
    expectReading(second, 3, true);
    expectReading(first, 2, false);
}
