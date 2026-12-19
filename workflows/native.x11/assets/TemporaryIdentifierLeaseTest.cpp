// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryIdentifierLease.h"

#include <pipelang/native_transferable_pair.hpp>
#include <algorithm>
#include <cassert>
#include <cstring>
#include <climits>
#include <cstdint>
#include <optional>
#include <thread>
#include <vector>

struct Owner {
    bool temporary = false;
    bool identifier = false;
    int mode = 0;
    int releases = 0;
    std::vector<int> calls;
};

using IdentifierOwner = pipelang::native::NativeLeaseOwner<Owner, &Acquire, &Release>;
namespace {
template<class Lease, class Status>
concept CanStart = requires(Lease& lease, Status (*entry)(pthread_t, typename Lease::StartContext*) noexcept) {
    lease.start(entry);
};

template<class Status>
concept CanFrame = requires(IdentifierOwner& lease, IdentifierOwner::Token token,
    Status (*entry)(pthread_t, IdentifierOwner::FrameContext*) noexcept) {
    lease.frame(token, entry);
    lease.frame<true>(token, entry);
};

// 2^32 is a nonzero failure whose low 32 bits are zero. Neither a start
// nor a frame may accept a callback that can silently publish that failure.
using PairOwner = pipelang::native::NativeTransferablePair<Owner, &Acquire, &Release>;
static_assert(CanStart<IdentifierOwner, int> && CanStart<PairOwner, int> && CanFrame<int>);
static_assert(!CanStart<IdentifierOwner, std::int64_t>);
static_assert(!CanStart<PairOwner, std::uint64_t>);
static_assert(!CanFrame<std::int64_t>);
}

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

extern "C" int borrowed_identifier(pthread_t owner, Owner* parent, unsigned long identifier, int mode) noexcept;

extern "C" int Observe(Owner* parent, unsigned long identifier, Record* settings, int mode)
{
    assert(identifier == ULONG_MAX && settings->marker == identifier);
    parent->calls.push_back(mode);
    return mode;
}

void verifyBorrowedIdentifier()
{
    Owner parent;
    const auto owner = pthread_self();
    assert(borrowed_identifier(owner, nullptr, ULONG_MAX, 1) == -2);
    assert(borrowed_identifier(owner, &parent, 0, 2) == -2);
    std::thread foreign([&] {
        assert(borrowed_identifier(owner, &parent, ULONG_MAX, 3) == -1);
    });
    foreign.join();
    assert(parent.calls.empty());
    assert(borrowed_identifier(owner, &parent, ULONG_MAX, 23) == 23);
    assert(borrowed_identifier(owner, &parent, ULONG_MAX, 0) == 0);
    assert((parent.calls == std::vector<int>{23, 0}));
    assert(parent.releases == 0);
}

extern "C" int borrowed_reply(pthread_t owner,
    Owner* parent,
    unsigned long identifier,
    int mode,
    int (*reply)[2]) noexcept;

void verifyBorrowedReply()
{
    Owner parent;
    const auto owner = pthread_self();
    int reply[2]{101, 202};
    alignas(int) unsigned char bytes[sizeof(reply) + 1]{};
    auto* misaligned = reinterpret_cast<int (*)[2]>(bytes + 1);
    assert(borrowed_reply(owner, &parent, ULONG_MAX, 9, nullptr) == -2);
    assert(borrowed_reply(owner, &parent, ULONG_MAX, 9, misaligned) == -2);
    std::thread foreign([&] {
        assert(borrowed_reply(owner, &parent, ULONG_MAX, 9, &reply) == -1);
    });
    foreign.join();
    assert(parent.calls.empty());

    assert(borrowed_reply(owner, &parent, ULONG_MAX, 1, &reply) == -2);
    assert(reply[0] == 101 && reply[1] == 202);
    assert(borrowed_reply(owner, &parent, ULONG_MAX, 2, &reply) == -2);
    assert(reply[0] == 101 && reply[1] == 202);
    assert(borrowed_reply(owner, &parent, ULONG_MAX, 3, &reply) == 3);
    assert(reply[0] == 101 && reply[1] == 202);
    assert(borrowed_reply(owner, &parent, ULONG_MAX, INT_MIN, &reply) == 0);
    assert(reply[0] == INT_MIN && reply[1] == -17);
    assert((parent.calls == std::vector<int>{1, 2, 3, INT_MIN}));
    assert(parent.releases == 0);
}

extern "C" int borrowed_packet(pthread_t owner,
    Owner* parent,
    unsigned long identifier,
    int mode,
    unsigned long clock,
    unsigned char (*reply)[16],
    std::size_t* length) noexcept;

void verifyBorrowedPacket()
{
    Owner parent;
    const auto owner = pthread_self();
    alignas(std::size_t) unsigned char bytes[16];
    std::fill_n(bytes, sizeof(bytes), 0xab);
    std::size_t length = 99;
    const auto query = [&](int mode, std::size_t* output) {
        return borrowed_packet(owner, &parent, ULONG_MAX, mode, ULONG_MAX - 1, &bytes, output);
    };
    assert(borrowed_packet(owner, &parent, ULONG_MAX, 9, 0, nullptr, &length) == -2);
    assert(query(9, nullptr) == -2);
    assert(query(9, reinterpret_cast<std::size_t*>(bytes + 8)) == -2);
    alignas(std::size_t) unsigned char storage[sizeof(length) + 1]{};
    assert(query(9, reinterpret_cast<std::size_t*>(storage + 1)) == -2);
    std::thread foreign([&] {
        assert(query(9, &length) == -1);
    });
    foreign.join();
    assert(parent.calls.empty());

    assert(query(2, &length) == -2 && length == 99);
    assert(query(3, &length) == 3 && length == 99);
    assert(query(0, &length) == 0 && length == 0);
    for (auto byte : bytes)
        assert(byte == 0xab);

    assert(query(1, &length) == 0 && length == sizeof(int));
    int status = 0;
    std::memcpy(&status, bytes, sizeof(status));
    assert(status == 1);
    for (std::size_t index = length; index < sizeof(bytes); ++index)
        assert(bytes[index] == 0xab);

    assert(query(INT_MIN, &length) == 0 && length == sizeof(bytes));
    unsigned long clock = 0;
    unsigned int total = 0;
    std::memcpy(&status, bytes, sizeof(status));
    std::memcpy(&clock, bytes + sizeof(status), sizeof(clock));
    std::memcpy(&total, bytes + sizeof(status) + sizeof(clock), sizeof(total));
    assert(status == INT_MIN && clock == ULONG_MAX - 1 && total == 17);
    assert((parent.calls == std::vector<int>{2, 3, 0, 1, INT_MIN}));
    assert(parent.releases == 0);
}

extern "C" int Name(Owner* parent, unsigned long identifier, const char* text)
{
    assert(identifier == ULONG_MAX);
    assert(std::strcmp(text, "window") == 0);
    parent->calls.push_back(8);
    return 9;
}

extern "C" int borrowed_text(pthread_t owner,
    Owner* parent,
    unsigned long identifier,
    const void* data,
    unsigned int size) noexcept;
extern "C" int text_reply(pthread_t owner,
    Owner* parent,
    unsigned long identifier,
    const void* data,
    unsigned int size,
    unsigned char (*reply)[4],
    std::size_t* length) noexcept;
extern "C" int leased_text(pthread_t owner,
    IdentifierOwner::FrameContext* frame,
    const void* data,
    unsigned int size) noexcept;

void verifyTextReply()
{
    Owner parent;
    const auto thread = pthread_self();
    unsigned char reply[4]{};
    std::size_t length = 99;
    constexpr char title[] = "window";
    auto* alias = reinterpret_cast<const unsigned char*>(&length);
    std::memcpy(&length, title, sizeof(title));
    assert(text_reply(thread, &parent, ULONG_MAX, alias, sizeof(title), &reply, &length) == -2);
    assert(std::memcmp(&length, title, sizeof(title)) == 0);
    length = 99;
    assert(text_reply(thread, &parent, ULONG_MAX, reply, 1, &reply, &length) == -2);
    assert(parent.calls.empty() && length == 99);
    assert(text_reply(thread, &parent, ULONG_MAX, title, sizeof(title), &reply, &length) == 0);
    int status = 0;
    std::memcpy(&status, reply, sizeof(status));
    assert(status == 9 && length == sizeof(status));
    assert(parent.calls == std::vector<int>{8});
}

void verifyIdentifierText()
{
    Owner parent;
    const auto thread = pthread_self();
    constexpr char title[] = "window";
    constexpr char embedded[] = "one\0two";
    assert(borrowed_text(thread, &parent, ULONG_MAX, nullptr, 0) == 2);
    assert(borrowed_text(thread, &parent, ULONG_MAX, nullptr, 1) == -2);
    assert(borrowed_text(thread, &parent, ULONG_MAX, title, sizeof(title) - 1) == -2);
    assert(borrowed_text(thread, &parent, ULONG_MAX, embedded, sizeof(embedded)) == -2);
    std::vector<char> maximum(1048577, 'a');
    assert(borrowed_text(thread, &parent, ULONG_MAX, maximum.data(), maximum.size()) == -2);
    std::thread foreign([&] {
        assert(borrowed_text(thread, &parent, ULONG_MAX, title, sizeof(title)) == -1);
    });
    foreign.join();
    assert(parent.calls.empty());
    assert(borrowed_text(thread, &parent, ULONG_MAX, title, sizeof(title)) == 9);
    assert(parent.calls == std::vector<int>{8});
    assert(parent.releases == 0);

    Owner other;
    IdentifierOwner owner;
    const auto start = owner.start(start_identifier, &parent, &other, 0);
    assert(start.token);
    const auto named = owner.frame(*start.token, leased_text, title, sizeof(title));
    assert(named.outcome == 9 && owner.active(*start.token));
    const auto invalid = owner.frame(*start.token, leased_text, embedded, sizeof(embedded));
    assert(invalid.outcome == -2 && invalid.cleanupStatus == 0);
    assert(!owner.active(*start.token) && parent.releases == 1);
    assert((parent.calls == std::vector<int>{8, 1, 2, 3, 8, 4}));
}

void verifyBorrowedParentRefusal()
{
    Owner parent;
    Owner other;
    pipelang::native::NativeTransferablePair<Owner, &Acquire, &Release> pair;
    const auto refused = pair.start(start_identifier, &parent, &other, 5);
    assert(refused.outcome == -2 && refused.cleanupStatus == 7);
    assert(!refused.parentCleanupStatus && !pair.borrow());
    assert(parent.releases == 1 && !parent.identifier);
    assert((parent.calls == std::vector<int>{1, 2, 3, 4}));
}

int main()
{
    verifyBorrowedParentRefusal();
    verifyIdentifierText();
    verifyTextReply();
    verifyBorrowedPacket();
    verifyBorrowedReply();
    verifyBorrowedIdentifier();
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
