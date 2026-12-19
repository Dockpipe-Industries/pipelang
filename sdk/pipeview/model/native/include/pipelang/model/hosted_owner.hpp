// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "result.hpp"

#include <atomic>
#include <list>
#include <memory>
#include <utility>

namespace pipelang::native_app_v19 {

// A service handle can be dropped elsewhere. Only its owner can touch the
// payload, including the scheduling scope and any injected callbacks.
class HostedOwnerStorage {
    struct Signal {
        std::atomic<bool> pending{false};
    };

    struct Slot {
        explicit Slot(std::shared_ptr<Signal> signal) : owner(std::move(signal)) {}

        const std::shared_ptr<Signal> owner;
        std::atomic<bool> detached{false};
        std::shared_ptr<void> payload;
    };

    struct Registry {
        Registry() { active_ = this; }

        ~Registry()
        {
            // Reject reentry before any application destructor runs.
            exited_ = true;
            active_ = nullptr;
            for (const auto& slot : slots)
                slot->payload.reset();
        }

        void drain() noexcept
        {
            if (draining || !signal->pending.exchange(false, std::memory_order_acquire))
                return;

            draining = true;
            // Bound the sweep to the slots present at entry. Destructors may
            // create or detach other handles, but cannot start a nested sweep.
            auto current = slots.begin();
            for (auto remaining = slots.size(); remaining != 0; --remaining) {
                if (!(*current)->detached.load(std::memory_order_acquire)) {
                    ++current;
                    continue;
                }
                auto retired = std::move((*current)->payload);
                current = slots.erase(current);
                retired.reset();
            }
            draining = false;
        }

        const std::shared_ptr<Signal> signal = std::make_shared<Signal>();
        std::list<std::shared_ptr<Slot>> slots;
        bool draining = false;
    };

protected:
    template<class Binding, class... Args>
    explicit HostedOwnerStorage(std::in_place_type_t<Binding>, Args&&... args)
    {
        if (exited_)
            throw model::ExecutionFailure("hosted service owner has exited");
        auto& registry = currentRegistry();
        registry.drain();
        slot_ = std::make_shared<Slot>(registry.signal);
        slot_->payload = std::make_shared<Binding>(std::forward<Args>(args)...);
        registry.slots.push_back(slot_);
    }

    HostedOwnerStorage(const HostedOwnerStorage&) = delete;
    HostedOwnerStorage& operator=(const HostedOwnerStorage&) = delete;

    ~HostedOwnerStorage()
    {
        slot_->detached.store(true, std::memory_order_release);
        slot_->owner->pending.store(true, std::memory_order_release);
        if (ownsThread()) {
            // A cleanup callback may itself own a short-lived service.
            // Release its payload synchronously even inside an outer sweep.
            slot_->payload.reset();
            active_->drain();
        }
    }

    template<class Binding>
    Binding* get() const noexcept
    {
        if (!ownsThread())
            return nullptr;
        active_->drain();
        return static_cast<Binding*>(slot_->payload.get());
    }

private:
    static Registry& currentRegistry()
    {
        static thread_local Registry registry;
        return registry;
    }

    bool ownsThread() const noexcept
    {
        return active_ && active_->signal == slot_->owner;
    }

    inline static thread_local Registry* active_ = nullptr;
    inline static thread_local bool exited_ = false;
    std::shared_ptr<Slot> slot_;
};

template<class Binding>
class HostedOwner final : private HostedOwnerStorage {
public:
    template<class... Args>
    explicit HostedOwner(Args&&... args)
        : HostedOwnerStorage(std::in_place_type<Binding>, std::forward<Args>(args)...)
    {
    }

    Binding* get() const noexcept
    {
        return HostedOwnerStorage::get<Binding>();
    }
};

}
