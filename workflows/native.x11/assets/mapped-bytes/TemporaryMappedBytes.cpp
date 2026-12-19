// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native_lease.hpp>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <utility>
#include <variant>

namespace {

void require(bool condition)
{
    if (!condition)
        std::abort();
}

struct Child {
    std::array<unsigned char, 8> bytes{};
    bool alive = true;
    bool mapped = false;
};

struct Owner {
    Child child;
    bool alive = true;
    int trace = 0;
    int maps = 0;
    int unmaps = 0;
};

void unmapBytes(Owner* owner, Child* child)
{
    require(owner->alive && child == &owner->child && child->alive && child->mapped);
    child->mapped = false;
    ++owner->unmaps;
    owner->trace = owner->trace * 10 + 1;
}

void differentUnmap(Owner* owner, Child* child)
{
    unmapBytes(owner, child);
}

using Lease = pipelang::native::NativeLeaseOwner<Owner, nullptr, nullptr>;
using Storage = pipelang::native::NativeMappedBytes<Owner, Child, &unmapBytes>;
using Error = pipelang::native::RetainedSlotsError;

template<class Provider>
concept MappingProvider = requires(Storage& value, Provider&& provider) {
    value.map(8, std::forward<Provider>(provider));
};

// These wide failures have zero low 32 bits: narrowing them previously admitted
// successful acquisition, including malformed-success cleanup for a null output.
inline constexpr auto signedWideFailure = [](void**) -> std::int64_t {
    return std::int64_t{1} << 32;
};

inline constexpr auto unsignedWideFailure = [](void**) -> std::uint64_t {
    return std::uint64_t{1} << 32;
};

inline constexpr auto exactStatus = [](void**) -> int {
    return 7;
};

inline constexpr auto shortStatus = [](void**) -> short {
    return 7;
};

static_assert(MappingProvider<decltype(exactStatus)>);
static_assert(MappingProvider<decltype(exactStatus)&>);
static_assert(!MappingProvider<decltype(signedWideFailure)>);
static_assert(!MappingProvider<decltype(signedWideFailure)&>);
static_assert(!MappingProvider<decltype(unsignedWideFailure)>);
static_assert(!MappingProvider<decltype(shortStatus)>);

pipelang::native::lease_detail::ReleaseStatus closeOwner(Owner* owner, std::uint64_t) noexcept
{
    require(owner->alive && !owner->child.alive && !owner->child.mapped);
    owner->alive = false;
    owner->trace = owner->trace * 10 + 3;
    return {false, 0};
}

pipelang::native::lease_detail::ReleaseStatus closeChild(Owner* owner, void* address) noexcept
{
    auto* child = static_cast<Child*>(address);
    require(owner->alive && child == &owner->child && child->alive && !child->mapped);
    child->alive = false;
    owner->trace = owner->trace * 10 + 2;
    return {false, 0};
}

int start(pthread_t, Lease::StartContext* frame, Owner* owner) noexcept
{
    frame->arm(owner, &closeOwner, {});
    frame->armOwnedChild(owner, &owner->child, &closeChild);
    frame->publish();
    return 0;
}

Storage* storage(Lease::FrameContext* frame)
{
    auto selected = frame->mappedBytes<Child, &unmapBytes>();
    require(std::holds_alternative<Storage*>(selected));
    return std::get<Storage*>(selected);
}

int map(Lease::FrameContext* frame, int providerStatus, bool nullSuccess)
{
    auto* owner = frame->owner();
    const auto result = storage(frame)->map(8, [=](void** output) {
        require(output && !*output && !owner->child.mapped);
        ++owner->maps;
        *output = owner->child.bytes.data();
        if (providerStatus != 0)
            return providerStatus;
        owner->child.mapped = true;
        if (nullSuccess)
            *output = nullptr;
        return 0;
    });
    if (nullSuccess) {
        require(std::get<Error>(result) == Error::MalformedSuccess);
        return 17;
    }
    return std::get<int>(result);
}

int mapFrame(pthread_t, Lease::FrameContext* frame, int outcome) noexcept
{
    require(map(frame, 0, false) == 0);
    const std::array<unsigned char, 4> bytes{2, 4, 6, 8};
    require(std::get<int>(storage(frame)->copyFrom(2, bytes.data(), bytes.size())) == 0);
    return outcome;
}

void checkNormalLifetime(bool explicitUnmap)
{
    Owner owner;
    Lease lease;
    const auto started = lease.start(&start, &owner);
    require(started.token.has_value());
    const auto token = *started.token;
    require(lease.frame(token, &mapFrame, 0).outcome == 0);
    require(lease.active(token) && owner.unmaps == 0);
    require(owner.child.bytes == std::array<unsigned char, 8>{0, 0, 2, 4, 6, 8, 0, 0});
    const auto inspect = [](pthread_t, Lease::FrameContext* frame, bool release) noexcept {
        auto* value = storage(frame);
        const auto unexpected = [] (void**) { std::abort(); return 0; };
        require(std::get<Error>(value->map(8, unexpected)) == Error::AlreadyAllocated);
        require(std::get<Error>(frame->mappedBytes<Child, &differentUnmap>()) == Error::WrongSchema);
        require(std::get<Error>(frame->retainedSlots<Child*, 1>()) == Error::WrongSchema);
        const unsigned char byte = 9;
        require(std::get<int>(value->copyFrom(7, &byte, 1)) == 0);
        require(std::get<int>(value->copyFrom(8, nullptr, 0)) == 0);
        require(std::get<Error>(value->copyFrom(8, &byte, 1)) == Error::InvalidIndex);
        require(std::get<Error>(value->copyFrom(0, nullptr, 1)) == Error::InvalidIndex);
        require(std::get<Error>(value->copyFrom(std::numeric_limits<unsigned long>::max(),
            &byte, std::numeric_limits<std::size_t>::max())) == Error::InvalidIndex);
        if (release) {
            require(std::get<int>(value->unmap()) == 0);
            require(std::get<Error>(value->unmap()) == Error::NotPublished);
            require(std::get<Error>(value->copyFrom(0, &byte, 1)) == Error::NotPublished);
        }
        return 0;
    };
    require(lease.frame(token, inspect, explicitUnmap).outcome == 0);
    require(lease.close(token).outcome == 0);
    require(owner.trace == 123 && owner.unmaps == 1 && owner.maps == 1);
    require(lease.retired(token) && !lease.discardedAllocation(token));
}

void checkRollback(int outcome)
{
    Owner owner;
    Lease lease;
    const auto token = *lease.start(&start, &owner).token;
    require(lease.frame(token, &mapFrame, outcome).outcome == outcome);
    require(lease.retired(token) && lease.discardedAllocation(token));
    require(owner.trace == 123 && owner.unmaps == 1);
    require(lease.close(token).outcome == Lease::Stale);
    Owner nextOwner;
    const auto nextToken = lease.start(&start, &nextOwner).token;
    require(nextToken.has_value());
    require(lease.close(*nextToken).outcome == 0);
    require(lease.retired(*nextToken));
    require(!lease.discardedAllocation(*nextToken));
}

void checkProviderFailure()
{
    Owner owner;
    Lease lease;
    const auto token = *lease.start(&start, &owner).token;
    const auto fail = [](pthread_t, Lease::FrameContext* frame) noexcept {
        auto* value = storage(frame);
        const auto unexpected = [] (void**) { std::abort(); return 0; };
        require(std::get<Error>(value->map(0, unexpected)) == Error::InvalidCount);
        require(map(frame, 7, false) == 7);
        require(std::get<Error>(value->unmap()) == Error::NotPublished);
        require(std::get<Error>(value->copyFrom(0, nullptr, 0)) == Error::NotPublished);
        return 7;
    };
    require(lease.frame(token, fail).outcome == 7);
    require(lease.active(token) && owner.unmaps == 0 && owner.maps == 1);
    require(lease.frame(token, &mapFrame, 0).outcome == 0);
    require(lease.close(token).outcome == 0);
    require(owner.trace == 123 && owner.maps == 2 && owner.unmaps == 1);
}

void checkNullSuccess()
{
    Owner owner;
    Lease lease;
    const auto token = *lease.start(&start, &owner).token;
    const auto nullMap = [](pthread_t, Lease::FrameContext* frame) noexcept {
        return map(frame, 0, true);
    };
    require(lease.frame(token, nullMap).outcome == 17);
    require(lease.retired(token) && lease.discardedAllocation(token));
    require(owner.trace == 123 && owner.unmaps == 1);
}

void checkDestructor()
{
    Owner owner;
    {
        Lease lease;
        const auto token = *lease.start(&start, &owner).token;
        require(lease.frame(token, &mapFrame, 0).outcome == 0);
    }
    require(owner.trace == 123 && owner.unmaps == 1);
}

void checkPendingExplicitUnmap()
{
    Owner owner;
    Lease lease;
    const auto token = *lease.start(&start, &owner).token;
    const auto release = [](pthread_t, Lease::FrameContext* frame) noexcept {
        require(map(frame, 0, false) == 0);
        require(std::get<int>(storage(frame)->unmap()) == 0);
        return 0;
    };
    require(lease.frame(token, release).outcome == 0);
    // Successful publication must clear the pending marker after explicit unmap.
    const auto diagnostic = [](pthread_t, Lease::FrameContext*) noexcept { return 9; };
    require(lease.frame(token, diagnostic).outcome == 9);
    require(lease.active(token) && owner.unmaps == 1);
    require(lease.close(token).outcome == 0);
    require(owner.trace == 123 && owner.unmaps == 1);
}

void checkFailedProviderRetirement()
{
    Owner owner;
    Lease lease;
    const auto token = *lease.start(&start, &owner).token;
    const auto failure = [](pthread_t, Lease::FrameContext* frame) noexcept {
        return map(frame, -7, false);
    };
    require(lease.frame(token, failure).outcome == -7);
    require(lease.retired(token) && !lease.discardedAllocation(token));
    require(owner.trace == 23 && owner.unmaps == 0 && owner.maps == 1);
}

}

int main()
{
    checkNormalLifetime(false);
    checkNormalLifetime(true);
    checkRollback(12);
    checkRollback(-12);
    checkProviderFailure();
    checkNullSuccess();
    checkDestructor();
    checkPendingExplicitUnmap();
    checkFailedProviderRetirement();
}
