// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryIdentifierLease.h"

#include <pipelang/native_lease.hpp>
#include <cassert>
#include <climits>
#include <cstdint>
#include <optional>
#include <vector>

struct Owner {
    bool temporary = false;
    bool identifier = false;
    int mode = 0;
    int releases = 0;
    std::vector<int> calls;
};

using IdentifierOwner = pipelang::native::NativeLeaseOwner<Owner, &Acquire, &Release>;
extern "C" int start_identifier(pthread_t owner, IdentifierOwner::StartContext* lease,
    Owner* parent, Owner* other, int mode) noexcept;
extern "C" int lexical_identifier(pthread_t owner, Owner* parent, Owner* other, int mode) noexcept;

extern "C" unsigned long Create(Owner* parent, int mode)
{
    assert(!parent->temporary && !parent->identifier);
    parent->mode = mode;
    parent->calls.push_back(1);
    if (mode == 3)
        return 0;
    parent->temporary = true;
    return 17;
}

extern "C" int Dispose(Owner* parent, unsigned long temporary)
{
    assert(parent->temporary && temporary == 17);
    parent->temporary = false;
    parent->calls.push_back(3);
    return parent->mode == 4 ? 1 : 0;
}

extern "C" unsigned long Acquire(Owner* parent, unsigned long temporary, Record* settings, int mode)
{
    assert(parent->temporary && temporary == 17);
    assert(settings != nullptr && settings->marker == 0 && settings->count == 0);
    assert(!parent->identifier && parent->mode == mode);
    parent->calls.push_back(2);
    if (mode == 1)
        return 0;
    parent->identifier = true;
    return ULONG_MAX;
}

extern "C" unsigned long AcquireLexical(Owner* parent, unsigned long source, unsigned long mask,
    Record* foreground, Record* background, int mode)
{
    assert(source == 17 && mask == 17);
    assert(foreground != nullptr && background != nullptr && foreground != background);
    assert(foreground->marker == 0 && foreground->count == 0);
    assert(background->marker == 0 && background->count == 0);
    return Acquire(parent, source, foreground, mode);
}

extern "C" int Release(Owner* parent, unsigned long identifier)
{
    assert(parent->identifier && identifier == ULONG_MAX);
    parent->identifier = false;
    ++parent->releases;
    parent->calls.push_back(4);
    return parent->mode == 5 ? 7 : 0;
}

namespace {

void verifyFailure(int mode, int outcome, std::vector<int> calls, int releases)
{
    Owner parent;
    Owner other;
    IdentifierOwner owner;
    const auto start = owner.start(start_identifier, &parent, &other, mode);
    assert(!start.token);
    assert(start.result.outcome == outcome);
    assert(!parent.temporary && !parent.identifier);
    assert(parent.calls == calls);
    assert(parent.releases == releases);
    assert(other.calls.empty());
}

void verifyLexicalIdentifier(int mode, int outcome, std::vector<int> calls, int releases)
{
    Owner parent;
    Owner other;
    assert(lexical_identifier(pthread_self(), &parent, &other, mode) == outcome);
    assert(!parent.temporary && !parent.identifier);
    assert(parent.calls == calls);
    assert(parent.releases == releases);
    assert(other.calls.empty());
}

void verifyPublishedIdentifier(int mode)
{
    Owner parent;
    Owner other;
    IdentifierOwner owner;
    const auto start = owner.start(start_identifier, &parent, &other, mode);
    assert(start.token && start.result.outcome == 0);
    assert(parent.identifier && !parent.temporary);
    assert(parent.releases == 0);
    assert((parent.calls == std::vector<int>{1, 2, 3}));
    assert(owner.identifier(*start.token) == std::optional<std::uint64_t>{ULONG_MAX});

    const auto busy = owner.start(start_identifier, &parent, &other, 0);
    assert(!busy.token && busy.result.outcome == IdentifierOwner::Busy);
    assert((parent.calls == std::vector<int>{1, 2, 3}));

    const auto closed = owner.close(*start.token);
    assert(closed.outcome == 0);
    assert(closed.cleanupStatus == (mode == 5 ? 7 : 0));
    assert(!parent.identifier && parent.releases == 1);
    assert((parent.calls == std::vector<int>{1, 2, 3, 4}));
    assert(!owner.identifier(*start.token));
    assert(owner.close(*start.token).outcome == IdentifierOwner::Stale);
    assert(parent.releases == 1);

    const auto next = owner.start(start_identifier, &parent, &other, 0);
    assert(next.token && next.result.outcome == 0);
    assert(!owner.identifier(*start.token));
    assert(owner.identifier(*next.token) == std::optional<std::uint64_t>{ULONG_MAX});
    assert(owner.close(*next.token).outcome == 0);
    assert(parent.releases == 2);
}

}

int main()
{
    verifyLexicalIdentifier(0, 0, {1, 2, 4, 3}, 1);
    verifyLexicalIdentifier(1, 1, {1, 2, 3}, 0);
    verifyLexicalIdentifier(2, 23, {1, 2, 4, 3}, 1);
    verifyLexicalIdentifier(3, 1, {1}, 0);
    verifyLexicalIdentifier(4, 31, {1, 2, 4, 3}, 1);
    verifyLexicalIdentifier(5, 32, {1, 2, 4, 3}, 1);

    verifyFailure(1, 1, {1, 2, 3}, 0);
    verifyFailure(2, 23, {1, 2, 3, 4}, 1);
    verifyFailure(3, 1, {1}, 0);
    verifyFailure(4, 31, {1, 2, 3, 4}, 1);
    verifyPublishedIdentifier(0);
    verifyPublishedIdentifier(5);

    Owner parent;
    Owner other;
    {
        IdentifierOwner owner;
        const auto start = owner.start(start_identifier, &parent, &other, 0);
        assert(start.token && parent.identifier && !parent.temporary);
    }
    assert(!parent.identifier && parent.releases == 1);
    assert((parent.calls == std::vector<int>{1, 2, 3, 4}));
}
