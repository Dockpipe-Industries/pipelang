// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeDependencyResources.hpp"

#include <atomic>
#include <limits>
#include <iterator>
#include <utility>

namespace pipelang::native_app_v19 {
namespace {

constexpr std::size_t maximumResources = 128;
std::atomic<std::int64_t> nextTicket{1};

std::int64_t reserveTicket() noexcept
{
    auto current = nextTicket.load(std::memory_order_relaxed);
    while (current < std::numeric_limits<std::int64_t>::max()) {
        if (nextTicket.compare_exchange_weak(current, current + 1, std::memory_order_relaxed))
            return current;
    }
    return 0;
}

}

thread_local NativeDependencyResources::Call* NativeDependencyResources::Call::active_ = nullptr;

bool NativeDependencyResources::Call::executing(const NativeDependencyResources& resources) noexcept
{
    for (auto* frame = active_; frame; frame = frame->previous_) {
        if (&frame->owner_ == &resources)
            return true;
    }
    return false;
}

bool NativeDependencyResources::empty() const noexcept
{
    // Nested owner boundaries must not drop retention during module loading.
    if (Call::executing(*this))
        return false;
    const std::lock_guard lock(mutex_);
    return entries_.empty() && pins_.empty();
}

bool NativeDependencyResources::contains(std::int64_t ticket) const noexcept
{
    const std::lock_guard lock(mutex_);
    const auto found = entries_.find(ticket);
    return found != entries_.end() && !found->second->discarded;
}

void NativeDependencyResources::clear() noexcept
{
    for (;;) {
        std::unique_ptr<Entry> retired;
        {
            const std::lock_guard lock(mutex_);
            if (entries_.empty())
                break;
            const auto last = std::prev(entries_.end());
            retired = std::move(last->second);
            entries_.erase(last);
        }
        // Native cleanup runs outside the registry mutex, in reverse ticket order.
    }
    // Module destructors may reenter the runtime.
    decltype(pins_) released;
    const std::lock_guard lock(mutex_);
    released.swap(pins_);
}

int NativeDependencyResources::Call::pin(const void* key, void* handle, pipelang_dependency_resource_dispose_v1* dispose)
{
    if (!key)
        return 0;
    const std::lock_guard lock(owner_.mutex_);
    if (owner_.pins_.contains(key))
        return 2;
    if (!handle || !dispose || owner_.pins_.size() >= maximumResources)
        return 0;
    owner_.pins_.try_emplace(key, handle, dispose);
    return 1;
}

void NativeDependencyResources::discard(std::int64_t ticket) noexcept
{
    const std::lock_guard lock(mutex_);
    const auto found = entries_.find(ticket);
    if (found != entries_.end())
        found->second->discarded = true;
}

void NativeDependencyResources::drainDiscarded() noexcept
{
    for (;;) {
        std::unique_ptr<Entry> retired;
        {
            const std::lock_guard lock(mutex_);
            auto found = entries_.begin();
            while (found != entries_.end() && (!found->second->discarded || found->second->leased))
                ++found;
            if (found == entries_.end())
                return;
            retired = std::move(found->second);
            entries_.erase(found);
        }
    }
}

NativeDependencyResources::Entry::~Entry()
{
    if (resource)
        dispose(resource);
}

NativeDependencyResources::Publication::~Publication()
{
    if (ticket_ != 0)
        owner_->finishPublication(ticket_, false);
}

void NativeDependencyResources::Publication::commit()
{
    if (ticket_ != 0) {
        owner_->finishPublication(ticket_, true);
        ticket_ = 0;
    }
}

void NativeDependencyResources::finishPublication(std::int64_t ticket, bool commit)
{
    std::unique_ptr<Entry> discarded;
    const std::lock_guard lock(mutex_);
    const auto found = entries_.find(ticket);
    if (commit) {
        found->second->leased = false;
    } else {
        discarded = std::move(found->second);
        entries_.erase(found);
    }
}

NativeDependencyResources::Call::Call(NativeDependencyResources& owner,
                                       const pipelang_dependency_request_v1& request) noexcept
    : owner_(owner), request_(request), previous_(std::exchange(active_, this))
{
}

NativeDependencyResources::Call::~Call()
{
    active_ = previous_;
    if (published_ != 0)
        owner_.finishPublication(published_, committed_);
    if (borrowed_ != 0) {
        std::unique_ptr<Entry> retired;
        const std::lock_guard lock(owner_.mutex_);
        auto found = owner_.entries_.find(borrowed_);
        if (retire_) {
            retired = std::move(found->second);
            owner_.entries_.erase(found);
        } else {
            found->second->leased = false;
        }
    }
    // Keep every peer leased while a retired primary runs its disposer above.
    const std::lock_guard lock(owner_.mutex_);
    for (std::size_t index = 0; index < peerCount_; ++index) {
        const auto found = owner_.entries_.find(peers_[index]);
        if (found != owner_.entries_.end())
            found->second->leased = false;
    }
}

void NativeDependencyResources::Call::commit(std::int64_t replyScalar) noexcept
{
    committed_ = published_ != 0 && replyScalar == published_;
}

void NativeDependencyResources::Call::deferPublication(std::int64_t replyScalar, Publication& publication) noexcept
{
    if (published_ != 0 && replyScalar == published_ && publication.ticket_ == 0) {
        publication.owner_ = &owner_;
        publication.ticket_ = std::exchange(published_, 0);
    }
}

NativeDependencyResources::Call* NativeDependencyResources::Call::active(
    const pipelang_dependency_request_v1* request) noexcept
{
    return active_ && &active_->request_ == request ? active_ : nullptr;
}

bool NativeDependencyResources::Call::publish(const void* type, void* resource,
                                               pipelang_dependency_resource_dispose_v1* dispose,
                                               std::int64_t* ticket)
{
    if (!type || !resource || !dispose || !ticket || published_ != 0)
        return false;
    auto entry = std::unique_ptr<Entry>(new Entry{type, nullptr, dispose, true});
    const std::lock_guard lock(owner_.mutex_);
    if (owner_.entries_.size() >= maximumResources)
        return false;
    const auto identifier = reserveTicket();
    if (identifier == 0)
        return false;
    auto added = owner_.entries_.emplace(identifier, std::move(entry));
    added.first->second->resource = resource;
    published_ = identifier;
    *ticket = identifier;
    return true;
}

void* NativeDependencyResources::Call::borrow(const void* type)
{
    if (borrowed_ != 0 || retire_)
        return nullptr;
    const std::lock_guard lock(owner_.mutex_);
    const auto found = owner_.entries_.find(request_.scalar);
    if (found == owner_.entries_.end() || found->second->type != type || found->second->leased || found->second->discarded)
        return nullptr;
    found->second->leased = true;
    borrowed_ = found->first;
    return found->second->resource;
}

pipelang_dependency_peer_v1 NativeDependencyResources::Call::borrowPeer(const void* type, std::int64_t ticket)
{
    if (!type || borrowed_ == 0 || retire_ || peerCount_ == peers_.size())
        return {nullptr, PIPELANG_DEPENDENCY_PEER_INVALID_V1};
    const std::lock_guard lock(owner_.mutex_);
    const auto found = owner_.entries_.find(ticket);
    if (found == owner_.entries_.end() || found->second->type != type || found->second->discarded)
        return {nullptr, PIPELANG_DEPENDENCY_PEER_STALE_V1};
    if (found->second->leased)
        return {nullptr, PIPELANG_DEPENDENCY_PEER_UNAVAILABLE_V1};
    found->second->leased = true;
    peers_[peerCount_++] = ticket;
    return {found->second->resource, PIPELANG_DEPENDENCY_PEER_ADMITTED_V1};
}

}

using ResourceCall = pipelang::native_app_v19::NativeDependencyResources::Call;

extern "C" std::int32_t pipelang_dependency_hosted_owner_v1(const pipelang_dependency_request_v1* request)
{
    const auto* call = ResourceCall::active(request);
    return call && call->onHostedOwner();
}

extern "C" std::int32_t pipelang_dependency_pin_v1(const pipelang_dependency_request_v1* request,
    const void* key, void* handle, pipelang_dependency_resource_dispose_v1* dispose)
{
    try {
        auto* call = ResourceCall::active(request);
        return call ? call->pin(key, handle, dispose) : 0;
    } catch (...) {
        return 0;
    }
}

extern "C" std::int32_t pipelang_dependency_publish_v1(const pipelang_dependency_request_v1* request,
    const void* type, void* resource, pipelang_dependency_resource_dispose_v1* dispose, std::int64_t* ticket)
{
    try {
        auto* call = ResourceCall::active(request);
        return call && call->publish(type, resource, dispose, ticket);
    } catch (...) {
        return 0;
    }
}

extern "C" void* pipelang_dependency_borrow_v1(const pipelang_dependency_request_v1* request, const void* type)
{
    try {
        auto* call = ResourceCall::active(request);
        return call ? call->borrow(type) : nullptr;
    } catch (...) {
        return nullptr;
    }
}

extern "C" pipelang_dependency_peer_v1 pipelang_dependency_borrow_peer_v1(
    const pipelang_dependency_request_v1* request, const void* type, std::int64_t ticket)
{
    try {
        auto* call = ResourceCall::active(request);
        return call ? call->borrowPeer(type, ticket)
            : pipelang_dependency_peer_v1{nullptr, PIPELANG_DEPENDENCY_PEER_INVALID_V1};
    } catch (...) {
        return {nullptr, PIPELANG_DEPENDENCY_PEER_UNAVAILABLE_V1};
    }
}

extern "C" void pipelang_dependency_retire_v1(const pipelang_dependency_request_v1* request)
{
    if (auto* call = ResourceCall::active(request))
        call->retire();
}
