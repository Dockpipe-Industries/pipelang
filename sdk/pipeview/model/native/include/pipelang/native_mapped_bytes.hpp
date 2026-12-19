// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "native_retained_slots_storage.hpp"
#include "native_retained_slots_error.hpp"

#include <cstddef>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>
#include <variant>

namespace pipelang::native {

/// The mapping schema occupies the existing retained-storage slot. Its lifetime
/// ends before the owning native child, unlike parent-owned retained handles.
class NativeMappedBytesStorage : public NativeRetainedSlotsStorage {
public:
    inline static const unsigned char identity = 0;

    const void* schema() const noexcept final { return &identity; }
    virtual const void* bindingSchema() const noexcept = 0;
};

template<class Owner, class Child, auto Unmap>
class NativeMappedBytes final : public NativeMappedBytesStorage {
    static_assert(std::is_invocable_v<decltype(Unmap), Owner*, Child*>);
    static_assert(std::is_void_v<std::invoke_result_t<decltype(Unmap), Owner*, Child*>>);

public:
    inline static const unsigned char bindingIdentity = 0;

    NativeMappedBytes(Owner* owner, Child* child) noexcept : owner_(owner), child_(child) {}
    ~NativeMappedBytes() noexcept override { releaseMapping(); }
    NativeMappedBytes(const NativeMappedBytes&) = delete;
    NativeMappedBytes& operator=(const NativeMappedBytes&) = delete;

    const void* bindingSchema() const noexcept override { return &bindingIdentity; }
    bool hasPendingAllocation() const noexcept override { return pending_; }

    void publish() noexcept override
    {
        if (pending_ && complete_) {
            pending_ = false;
            published_ = mapped_;
        }
    }

    /// Provider statuses follow the native cint contract exactly; accepting a
    /// wider result could narrow a nonzero failure into successful acquisition.
    template<class Provider>
        requires std::is_same_v<std::invoke_result_t<Provider, void**>, int>
    std::variant<int, RetainedSlotsError> map(unsigned long length, Provider&& provider)
    {
        if (attemptedSuccess_)
            return RetainedSlotsError::AlreadyAllocated;
        if (length == 0 || length > std::numeric_limits<std::size_t>::max())
            return RetainedSlotsError::InvalidCount;

        void* address = nullptr;
        const int status = std::forward<Provider>(provider)(&address);
        if (status != 0)
            return status;

        attemptedSuccess_ = true;
        mapped_ = true;
        pending_ = true;
        address_ = static_cast<unsigned char*>(address);
        length_ = static_cast<std::size_t>(length);
        if (!address_)
            return RetainedSlotsError::MalformedSuccess;
        complete_ = true;
        return status;
    }

    /// Copy through a checked borrow; the native mapping address never escapes.
    std::variant<int, RetainedSlotsError> copyFrom(unsigned long offset,
        const void* source, std::size_t count) noexcept
    {
        if (!mapped_ || !address_ || (!pending_ && !published_))
            return RetainedSlotsError::NotPublished;
        if (offset > length_ || count > length_ - static_cast<std::size_t>(offset) ||
            (count != 0 && !source))
            return RetainedSlotsError::InvalidIndex;
        if (count != 0)
            std::memmove(address_ + static_cast<std::size_t>(offset), source, count);
        return 0;
    }

    std::variant<int, RetainedSlotsError> unmap() noexcept
    {
        if (!mapped_)
            return RetainedSlotsError::NotPublished;
        return releaseMapping();
    }

private:
    int releaseMapping() noexcept
    {
        if (!std::exchange(mapped_, false))
            return 0;
        address_ = nullptr;
        length_ = 0;
        published_ = false;
        // Keep pending_ until the owning frame admits or rolls back this call.
        Unmap(owner_, child_);
        return 0;
    }

    Owner* owner_;
    Child* child_;
    unsigned char* address_ = nullptr;
    std::size_t length_ = 0;
    bool attemptedSuccess_ = false;
    bool mapped_ = false;
    bool pending_ = false;
    bool complete_ = false;
    bool published_ = false;
};

}
