// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "native_retained_slots_error.hpp"
#include "native_retained_slots_storage.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <variant>

namespace pipelang::native {

/// One write-once bounded batch, released exclusively by its native parent.
/// Nonzero provider status promises that no resources escaped. A successful
/// allocation remains private until the complete owning frame returns zero.
template<class Handle, std::size_t Extent>
class NativeRetainedSlots final : public NativeRetainedSlotsStorage {
    static_assert(std::is_pointer_v<Handle>);
    static_assert(Extent > 0 && Extent <= 64);

public:
    inline static const unsigned char identity = 0;

    const void* schema() const noexcept override { return &identity; }
    bool hasPendingAllocation() const noexcept override { return allocated_; }
    bool isPublished() const noexcept { return published_; }
    std::size_t count() const noexcept { return published_ || complete_ ? count_ : 0; }

    void publish() noexcept override
    {
        if (allocated_ && complete_) {
            values_ = pending_;
            pending_ = {};
            published_ = true;
            allocated_ = false;
            complete_ = false;
        }
    }

    /// Invoke only after count and write-once checks. A malformed successful
    /// provider has allocated parent-owned objects and must retire the parent.
    template<class Provider>
    auto fill(std::size_t count, Provider&& provider)
        -> std::variant<std::invoke_result_t<Provider, Handle*>, RetainedSlotsError>
    {
        return fillCounted(count, std::forward<Provider>(provider));
    }

    /// The provider receives the full capacity and returns a live prefix.
    /// The reference is local to this call and never retained in the lease.
    template<class Count, class Provider>
    auto fillCounted(Count& count, Provider&& provider)
        -> std::variant<std::invoke_result_t<Provider, Handle*>, RetainedSlotsError>
    {
        static_assert(std::is_unsigned_v<Count>);
        if (count != Extent)
            return RetainedSlotsError::InvalidCount;
        if (published_ || allocated_)
            return RetainedSlotsError::AlreadyAllocated;
        pending_ = {};
        const auto status = std::forward<Provider>(provider)(pending_.data());
        if (static_cast<std::int64_t>(status) != 0) {
            pending_ = {};
            return status;
        }
        allocated_ = true;
        if (count == 0 || count > Extent)
            return RetainedSlotsError::MalformedSuccess;
        for (std::size_t index = 0; index < count; ++index) {
            if (!pending_[index])
                return RetainedSlotsError::MalformedSuccess;
            for (std::size_t previous = 0; previous < index; ++previous) {
                if (pending_[previous] == pending_[index])
                    return RetainedSlotsError::MalformedSuccess;
            }
        }
        for (std::size_t index = count; index < Extent; ++index)
            pending_[index] = nullptr;
        count_ = static_cast<std::uint8_t>(count);
        complete_ = true;
        return status;
    }

    /// A complete pending batch may be consumed privately in its creating frame.
    /// No element is visible while the provider result is partial or malformed.
    std::variant<Handle, RetainedSlotsError> at(std::size_t index) const
    {
        if (index >= Extent || ((published_ || complete_) && index >= count_))
            return RetainedSlotsError::InvalidIndex;
        if (published_)
            return values_[index];
        if (allocated_ && complete_)
            return pending_[index];
        return RetainedSlotsError::NotPublished;
    }

private:
    std::array<Handle, Extent> values_{};
    std::array<Handle, Extent> pending_{};
    std::uint8_t count_ = 0;
    bool allocated_ = false;
    bool complete_ = false;
    bool published_ = false;
};

}
