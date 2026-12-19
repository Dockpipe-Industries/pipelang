// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "native_retained_slots.hpp"

namespace pipelang::native {

/// A pool releases its children together. Forgetting the current reference
/// never frees a child or changes a command that already references it.
template<class Handle>
class NativeStagedSlot final : public NativeRetainedSlotsStorage {
public:
    inline static const unsigned char identity = 0;

    const void* schema() const noexcept override { return &identity; }
    bool hasPendingAllocation() const noexcept override { return slot_.hasPendingAllocation(); }
    bool isPublished() const noexcept { return slot_.isPublished(); }
    std::size_t count() const noexcept { return slot_.count(); }
    void publish() noexcept override { slot_.publish(); }

    bool discard() noexcept
    {
        if (hasPendingAllocation())
            return false;
        slot_ = {};
        return true;
    }

    template<class Provider>
    auto fill(std::size_t count, Provider&& provider)
    {
        return slot_.fill(count, std::forward<Provider>(provider));
    }

    auto at(std::size_t index) const
    {
        return slot_.at(index);
    }

private:
    NativeRetainedSlots<Handle, 1> slot_;
};

}
