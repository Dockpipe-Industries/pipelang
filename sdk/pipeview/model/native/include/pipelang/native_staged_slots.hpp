// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "native_staged_slot.hpp"

#include <array>
#include <cstddef>

namespace pipelang::native {

/// The pool owns all native children. A frame selects individual references
/// for replacement, then commits its pending allocations together.
template<class Handle, std::size_t Extent>
class NativeStagedSlots final : public NativeRetainedSlotsStorage {
    static_assert(Extent > 0 && Extent <= 64);

public:
    inline static const unsigned char identity = 0;

    /// Identify the pool by both handle type and slot count.
    const void* schema() const noexcept override { return &identity; }

    /// Report whether any slot still holds an allocation awaiting publication.
    bool hasPendingAllocation() const noexcept override
    {
        for (const auto& slot : slots_) {
            if (slot.hasPendingAllocation())
                return true;
        }
        return false;
    }

    /// Commit pending allocations across all slots when the frame succeeds.
    void publish() noexcept override
    {
        for (auto& slot : slots_)
            slot.publish();
    }

    /// Return null for an out-of-range index or an unpublished slot.
    const NativeStagedSlot<Handle>* published(std::size_t index) const noexcept
    {
        if (index >= Extent || !slots_[index].isPublished())
            return nullptr;
        return &slots_[index];
    }

    /// Select storage without publishing it. Return null for an out-of-range index.
    NativeStagedSlot<Handle>* writable(std::size_t index) noexcept
    {
        if (index >= Extent)
            return nullptr;
        return &slots_[index];
    }

private:
    std::array<NativeStagedSlot<Handle>, Extent> slots_;
};

}
