// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "result.hpp"

#include <atomic>
#include <cstddef>
#include <memory>
#include <utility>

namespace pipelang::model {

/// An explicit reservation for a bounded graph of owned byte/text storage.
/// Individual values retain their existing limits. Copies share one reservation;
/// storage keeps it alive until the final owner retires, including failed frames.
class ByteGraphBudget {
    struct State {
        explicit State(std::size_t limit) : maximum(limit) {}
        ~State() { reserved().fetch_sub(maximum, std::memory_order_acq_rel); }

        static std::atomic<std::size_t>& reserved() {
            static std::atomic<std::size_t> bytes{0};
            return bytes;
        }

        std::size_t maximum;
        std::atomic<std::size_t> retained{0};
    };

    struct Allocation {
        Allocation(std::shared_ptr<State> owner, std::size_t size)
            : state(std::move(owner)), bytes(size) {}
        ~Allocation() { state->retained.fetch_sub(bytes, std::memory_order_acq_rel); }

        std::shared_ptr<State> state;
        std::size_t bytes;
    };

public:
    static constexpr std::size_t defaultMaximumBytes = 32 * 1024 * 1024;
    static constexpr std::size_t maximumReservationBytes = 512 * 1024 * 1024;

    ByteGraphBudget() = default;

    /// Reserve before constructing a graph. Refusal leaves all prior owners live.
    static Result<ByteGraphBudget> reserve(std::size_t bytes) {
        if (bytes == 0 || bytes > maximumReservationBytes)
            return Result<ByteGraphBudget>::Failure("byte graph reservation must be between 1 and 536870912 bytes");
        auto& total = State::reserved();
        auto current = total.load(std::memory_order_acquire);
        while (true) {
            if (bytes > maximumReservationBytes - current)
                return Result<ByteGraphBudget>::Failure("byte graph aggregate reservation limit exceeded");
            if (total.compare_exchange_weak(current, current + bytes, std::memory_order_acq_rel))
                break;
        }
        std::shared_ptr<State> state;
        try {
            state = std::make_shared<State>(bytes);
        } catch (...) {
            total.fetch_sub(bytes, std::memory_order_acq_rel);
            throw;
        }
        ByteGraphBudget budget;
        budget.state_ = std::move(state);
        return Result<ByteGraphBudget>::Success(std::move(budget));
    }

    std::size_t maximumBytes() const noexcept { return state_ ? state_->maximum : defaultMaximumBytes; }
    std::size_t retainedBytes() const noexcept {
        return state_ ? state_->retained.load(std::memory_order_acquire) : 0;
    }
    bool selected() const noexcept { return bool(state_); }
    const void* identity() const noexcept { return state_.get(); }
    static std::size_t reservedBytes() noexcept { return State::reserved().load(std::memory_order_acquire); }

    /// Charge a unique backing allocation. Aliases retain the same lease.
    std::shared_ptr<const void> retain(std::size_t bytes) const {
        if (!state_ || bytes == 0)
            return {};
        auto current = state_->retained.load(std::memory_order_acquire);
        while (true) {
            if (bytes > state_->maximum - current)
                throw EvaluationLimitFailure("byte graph retained storage limit exceeded");
            if (state_->retained.compare_exchange_weak(current, current + bytes, std::memory_order_acq_rel))
                break;
        }
        try {
            return std::make_shared<Allocation>(state_, bytes);
        } catch (...) {
            state_->retained.fetch_sub(bytes, std::memory_order_acq_rel);
            throw;
        }
    }

private:
    std::shared_ptr<State> state_;
};

}
