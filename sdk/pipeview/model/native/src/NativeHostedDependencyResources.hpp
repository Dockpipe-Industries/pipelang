// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NativeDependencyResources.hpp"

#include <pipelang/model/result.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace pipelang::native_app_v19 {

// The receiver owns its registry. Only registries with live native resources
// receive a strong owner-thread retention lease, so foreign-thread destruction
// schedules native cleanup without running it on the destroying thread.
class NativeHostedDependencyResources final {
private:
    struct State {
        NativeDependencyResources resources{std::this_thread::get_id()};
        std::atomic<bool> attached{true};
        std::atomic<bool> closed{false};
    };

    class OwnerRegistry {
    public:
        OwnerRegistry() { active_ = this; }

        ~OwnerRegistry()
        {
            closing_ = true;
            ownerExited_ = true;
            // Tombstone every binding before any native callback can reenter.
            for (const auto& weak : known_) {
                if (const auto state = weak.lock())
                    state->closed.store(true, std::memory_order_release);
            }
            for (const auto& weak : known_) {
                if (const auto state = weak.lock())
                    state->resources.clear();
            }
            active_ = nullptr;
        }

        bool closing() const noexcept { return closing_; }

        void remember(const std::shared_ptr<State>& state)
        {
            std::erase_if(known_, [](const auto& item) { return item.expired(); });
            known_.push_back(state);
        }

        void retain(const std::shared_ptr<State>& state)
        {
            if (std::find(live_.begin(), live_.end(), state) == live_.end())
                live_.push_back(state);
        }

        void sweep() noexcept
        {
            if (sweeping_ || closing_)
                return;
            sweeping_ = true;
            const auto pending = live_.size();
            std::size_t position = 0;
            // A disposer can append new bindings. Keep no vector iterator or
            // reference across a native callback, and bound this boundary's work.
            for (std::size_t processed = 0; processed < pending && position < live_.size(); ++processed) {
                const auto state = live_[position];
                if (!state->attached.load(std::memory_order_acquire)) {
                    state->closed.store(true, std::memory_order_release);
                    state->resources.clear();
                } else {
                    state->resources.drainDiscarded();
                }
                if (state->resources.empty())
                    live_.erase(live_.begin() + static_cast<std::ptrdiff_t>(position));
                else
                    ++position;
            }
            std::erase_if(known_, [](const auto& item) { return item.expired(); });
            sweeping_ = false;
        }

    private:
        bool closing_ = false;
        bool sweeping_ = false;
        std::vector<std::weak_ptr<State>> known_;
        std::vector<std::shared_ptr<State>> live_;
    };

public:
    NativeHostedDependencyResources() = default;
    NativeHostedDependencyResources(const NativeHostedDependencyResources&) = delete;
    NativeHostedDependencyResources& operator=(const NativeHostedDependencyResources&) = delete;

    ~NativeHostedDependencyResources() { retireBinding(); }

    void retireBinding() noexcept
    {
        if (state_) {
            state_->attached.store(false, std::memory_order_release);
            if (threadIdentity() == owner_ && !state_->closed.exchange(true, std::memory_order_acq_rel)) {
                state_->resources.clear();
                ownerBoundary();
            }
        }
    }

    static void ownerBoundary() noexcept
    {
        if (active_ && !active_->closing())
            active_->sweep();
    }

    NativeDependencyResources& resources()
    {
        if (owner_ == 0 || threadIdentity() != owner_ || ownerExited_ ||
            (active_ && active_->closing()) || (state_ && state_->closed.load(std::memory_order_acquire)))
            throw model::ExecutionFailure("native hosted dependencies require their live owning thread");
        ownerBoundary();
        if (!state_) {
            auto state = std::make_shared<State>();
            registry().remember(state);
            state_ = std::move(state);
        }
        // A read-only call can pin a library even if it never publishes a
        // ticket. Retain before entering the provider, including on failure.
        registry().retain(state_);
        return state_->resources;
    }

    // The binding lends one read-only input for the duration of a synchronous
    // invocation. The ticket is never a pointer and cannot be reused.
    std::int64_t lend(std::span<const std::uint8_t> bytes)
    {
        if (owner_ == 0 || owner_ != threadIdentity() || ownerExited_ || inputTicket_ != 0)
            throw model::ExecutionFailure("hosted input requires its idle owner");
        auto next = nextInput_.load(std::memory_order_relaxed);
        while (next < std::numeric_limits<std::int64_t>::max()) {
            if (nextInput_.compare_exchange_weak(next, next + 1, std::memory_order_relaxed)) {
                input_ = bytes;
                inputTicket_ = next;
                return next;
            }
        }
        throw model::ExecutionFailure("hosted input identities exhausted");
    }

    void endInput() noexcept
    {
        inputTicket_ = 0;
        input_ = {};
    }

    std::optional<std::span<const std::uint8_t>> input(std::int64_t ticket) const noexcept
    {
        if (owner_ != threadIdentity() || ownerExited_ || ticket == 0 || ticket != inputTicket_)
            return std::nullopt;
        return input_;
    }

    bool contains(std::int64_t ticket) const noexcept
    {
        return state_ && !state_->closed.load(std::memory_order_acquire) && state_->resources.contains(ticket);
    }

    void discard(std::int64_t ticket) noexcept
    {
        if (!state_ || state_->closed.load(std::memory_order_acquire))
            return;
        state_->resources.discard(ticket);
        if (threadIdentity() == owner_)
            ownerBoundary();
    }

private:
    static std::uint64_t threadIdentity() noexcept
    {
        static thread_local const auto identity = [] {
            auto next = nextThread_.load(std::memory_order_relaxed);
            while (next < std::numeric_limits<std::uint64_t>::max()) {
                if (nextThread_.compare_exchange_weak(next, next + 1, std::memory_order_relaxed))
                    return next;
            }
            return std::uint64_t{0};
        }();
        return identity;
    }

    static OwnerRegistry& registry()
    {
        static thread_local OwnerRegistry owner;
        return owner;
    }

    inline static std::atomic<std::int64_t> nextInput_{1};
    std::int64_t inputTicket_ = 0;
    std::span<const std::uint8_t> input_;
    inline static std::atomic<std::uint64_t> nextThread_{1};
    inline static thread_local OwnerRegistry* active_ = nullptr;
    inline static thread_local bool ownerExited_ = false;
    const std::uint64_t owner_ = threadIdentity();
    std::shared_ptr<State> state_;
};

}
