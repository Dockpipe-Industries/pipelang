// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "native_lease.hpp"

namespace pipelang::native {

/// A single published pair whose provider permits final release on another
/// thread. All access must be externally serialized. Only close or destruction
/// may follow an exclusive handoff, after every borrower has stopped.
template<class Owner, auto Acquisition, auto Release>
class NativeTransferablePair {
    using Lease = NativeLeaseOwner<Owner, Acquisition, Release>;
    using Resource = lease_detail::Resource<Owner>;

public:
    using StartContext = typename Lease::StartContext;

    struct Borrow {
        Owner* parent;
        std::uint64_t identifier;
    };

    NativeTransferablePair() = default;
    NativeTransferablePair(const NativeTransferablePair&) = delete;
    NativeTransferablePair& operator=(const NativeTransferablePair&) = delete;

    /// Release an outstanding pair in the generated child-then-parent order.
    ~NativeTransferablePair() noexcept
    {
        if (busy_)
            std::terminate();
        if (resource_.release)
            close();
    }

    /// Run a generated start on the construction thread. Failed attempts may
    /// be retried. Reject and unwind incomplete or unrelated lease shapes.
    template<class Entry, class... Arguments>
        requires lease_detail::LeaseEntry<Entry, StartContext, Arguments...>
    LeaseResult start(Entry entry, Arguments&&... arguments) noexcept
    {
        if (!onOwnerThread())
            return {Lease::WrongThread};
        if (busy_ || published_)
            return {Lease::Busy};

        typename Lease::Invocation invocation(busy_);
        Lease source;
        auto started = source.start(entry, std::forward<Arguments>(arguments)...);
        if (!started.token) {
            if (started.result.outcome == 0)
                started.result.outcome = -2;
            return started.result;
        }

        auto& pending = source.resource_;
        if (!pending.parentRelease || !pending.hasIdentifier || !pending.owner ||
            !pending.identifier || pending.retainedSlots || pending.retainedStorage ||
            pending.childRelease || pending.phasedRelease || pending.retainedRelease)
            return pending.close(-2);

        resource_ = std::exchange(pending, {});
        published_ = true;
        return started.result;
    }

    /// Borrow the live pair on the construction thread. Borrowers must finish
    /// before child loss, handoff or cleanup.
    std::optional<Borrow> borrow() const noexcept
    {
        if (!onOwnerThread() || busy_ || !resource_.handleActive())
            return {};
        return Borrow{resource_.owner, resource_.identifier};
    }

    /// Acknowledge provider-confirmed destruction of this exact child. Keep
    /// the parent for dependent teardown and suppress a second child release.
    LeaseResult childDestroyed(std::uint64_t identifier) noexcept
    {
        if (!onOwnerThread())
            return {Lease::WrongThread};
        if (busy_)
            return {Lease::Busy};
        if (!resource_.handleActive() || resource_.identifier != identifier)
            return {Lease::Stale};
        resource_.forgetLostChild();
        return {0};
    }

    /// Close once under exclusive ownership. Preserve both native statuses.
    LeaseResult close() noexcept
    {
        if (busy_)
            return {Lease::Busy};
        if (!resource_.release)
            return {Lease::Stale};
        typename Lease::Invocation invocation(busy_);
        return resource_.close();
    }

private:
    bool onOwnerThread() const noexcept
    {
        return thread_ == lease_detail::threadIdentity();
    }

    const std::uint64_t thread_ = lease_detail::threadIdentity();
    Resource resource_;
    bool busy_ = false;
    bool published_ = false;
};

}
