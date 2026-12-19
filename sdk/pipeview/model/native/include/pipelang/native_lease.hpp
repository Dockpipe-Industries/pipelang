// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "native_retained_slots.hpp"
#include "native_staged_slots.hpp"
#include "native_mapped_bytes.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <pthread.h>
#include <type_traits>
#include <utility>

namespace pipelang::native {

struct LeaseResult {
    int outcome;
    std::optional<int> cleanupStatus = {};
    std::optional<int> parentCleanupStatus = {};
};

namespace lease_detail {

// Entry status is the native cint ABI. A wider failure could otherwise
// become zero before publication or retirement is decided.
template<class Entry, class Context, class... Arguments>
concept LeaseEntry = std::is_same_v<
    std::invoke_result_t<Entry&, const pthread_t&, Context*, Arguments&&...>, int>;

template<class Enum>
inline constexpr unsigned char enumIdentity = 0;

inline std::uint64_t nextIdentity() noexcept
{
    static std::atomic<std::uint64_t> next{1};
    const auto identity = next.fetch_add(1, std::memory_order_relaxed);
    if (identity == std::numeric_limits<std::uint64_t>::max())
        std::terminate();
    return identity;
}

inline std::uint64_t threadIdentity() noexcept
{
    static thread_local const auto identity = nextIdentity();
    return identity;
}

// The generated object and its host can use different C++ standard libraries.
struct ReleaseStatus {
    bool reported;
    int value;
};

struct CompositeReleaseStatus {
    ReleaseStatus resource;
    ReleaseStatus storage;
};

enum class ReleasePhase { Handle, Storage, Destroy };

struct ResourceKey {
    unsigned position = 0;
    std::uint64_t value = 0;

    bool overlaps(ResourceKey other) const noexcept
    {
        return position == 0 || position != other.position || value == other.value;
    }
};

template<class Owner>
struct Resource {
    using Release = ReleaseStatus (*)(Owner*, std::uint64_t) noexcept;
    using RetainedRelease = CompositeReleaseStatus (*)(void*, std::uint64_t) noexcept;
    using PhasedRelease = ReleaseStatus (*)(void*, std::uint64_t, ReleasePhase) noexcept;

    Owner* owner = nullptr;
    Release release = nullptr;
    ResourceKey key;
    std::uint64_t identifier = 0;
    Release parentRelease = nullptr;
    bool hasIdentifier = false;
    void* retainedStorage = nullptr;
    RetainedRelease retainedRelease = nullptr;
    using ChildRelease = ReleaseStatus (*)(Owner*, void*) noexcept;
    void* child = nullptr;
    ChildRelease childRelease = nullptr;
    PhasedRelease phasedRelease = nullptr;
    const char* retainedText = nullptr;
    std::size_t retainedCapacity = 0;
    bool handleReleased = false;
    bool storageReleased = false;
    std::unique_ptr<NativeRetainedSlotsStorage> retainedSlots{};
    const void* enumType = nullptr;
    std::uint64_t enumBits = 0;

    bool parentOnly() const noexcept
    {
        return parentRelease && !hasIdentifier;
    }

    bool handleActive() const noexcept
    {
        return release && !parentOnly() && (!phasedRelease || !handleReleased);
    }

    bool storageActive() const noexcept
    {
        return release && phasedRelease && !storageReleased;
    }

    std::optional<ReleaseStatus> releaseHandle() noexcept
    {
        if (!phasedRelease || handleReleased)
            return {};
        handleReleased = true;
        return phasedRelease(retainedStorage, identifier, ReleasePhase::Handle);
    }

    std::optional<ReleaseStatus> releaseStorage() noexcept
    {
        if (!phasedRelease || !handleReleased || storageReleased)
            return {};
        storageReleased = true;
        return phasedRelease(retainedStorage, identifier, ReleasePhase::Storage);
    }

    bool commitStorage() noexcept
    {
        if (!phasedRelease || !handleReleased || storageReleased)
            return false;
        storageReleased = true;
        return true;
    }

    bool conflicts(Owner* candidate, ResourceKey candidateKey) const noexcept
    {
        return release && owner == candidate && key.overlaps(candidateKey);
    }

    void forgetLostChild() noexcept
    {
        if (!parentRelease || !hasIdentifier)
            std::terminate();
        identifier = 0;
        hasIdentifier = false;
    }

    LeaseResult close(int outcome = 0) noexcept
    {
        enumType = nullptr;
        enumBits = 0;
        // Unmap before child release. Retain other addresses through parent cleanup.
        auto slots = std::move(retainedSlots);
        if (slots && slots->schema() == &NativeMappedBytesStorage::identity)
            slots.reset();
        LeaseResult result{outcome};
        const auto callback = std::exchange(release, nullptr);
        const auto parent = std::exchange(parentRelease, nullptr);
        const auto address = std::exchange(owner, nullptr);
        const auto retained = std::exchange(retainedRelease, nullptr);
        const auto releaseChild = std::exchange(childRelease, nullptr);
        if (releaseChild) {
            if (!callback || retained || parent || phasedRelease || !child)
                std::terminate();
            const auto childStatus = releaseChild(address, std::exchange(child, nullptr));
            if (childStatus.reported)
                result.cleanupStatus = childStatus.value;
            const auto parentStatus = callback(address, 0);
            if (parentStatus.reported)
                result.parentCleanupStatus = parentStatus.value;
            return result;
        }
        if (phasedRelease) {
            if (!callback || parent || retained)
                std::terminate();
            const auto first = releaseHandle();
            const auto second = releaseStorage();
            const auto phased = std::exchange(phasedRelease, nullptr);
            const auto storage = std::exchange(retainedStorage, nullptr);
            phased(storage, std::exchange(identifier, 0), ReleasePhase::Destroy);
            retainedText = nullptr;
            retainedCapacity = 0;
            if (first && first->reported)
                result.cleanupStatus = first->value;
            if (second && second->reported)
                result.parentCleanupStatus = second->value;
        } else if (retained) {
            if (!callback || parent)
                std::terminate();
            const auto storage = std::exchange(retainedStorage, nullptr);
            const auto status = retained(storage, std::exchange(identifier, 0));
            if (status.resource.reported)
                result.cleanupStatus = status.resource.value;
            if (status.storage.reported)
                result.parentCleanupStatus = status.storage.value;
        } else if (callback && (!parent || hasIdentifier)) {
            const auto status = callback(address, std::exchange(identifier, 0));
            if (status.reported)
                result.cleanupStatus = status.value;
        }
        if (parent) {
            const auto status = parent(address, 0);
            if (status.reported)
                result.parentCleanupStatus = status.value;
        }
        return result;
    }
};

}

template<class Owner, auto Acquisition, auto Release>
class NativeLeaseOwner;

template<class Owner, auto Acquisition, auto Release>
class NativeTransferablePair;

template<class Owner, auto Acquisition, auto Release>
class NativeLeaseStart {
    friend class NativeLeaseOwner<Owner, Acquisition, Release>;
    using Resource = lease_detail::Resource<Owner>;

    NativeLeaseStart() = default;
    NativeLeaseStart(const NativeLeaseStart&) = delete;
    NativeLeaseStart& operator=(const NativeLeaseStart&) = delete;

    Resource resource_;
    bool publish_ = false;

public:
    // Called by the checked generated entry.
    bool canAcquire() const noexcept { return !resource_.release; }
    bool conflicts(Owner* owner, lease_detail::ResourceKey key) const noexcept
    {
        return resource_.conflicts(owner, key);
    }
    void arm(Owner* owner, typename Resource::Release release, lease_detail::ResourceKey key,
             std::uint64_t identifier = 0, bool hasIdentifier = false) noexcept
    {
        resource_ = {owner, release, key, identifier};
        resource_.hasIdentifier = hasIdentifier || identifier != 0;
    }

    /// Retain compiler-owned construction storage with a composite cleanup.
    /// The logical owner remains null, preserving ownerless resource admission.
    void armRetained(void* storage, typename Resource::RetainedRelease release,
        lease_detail::ResourceKey key, std::uint64_t identifier) noexcept
    {
        resource_ = {nullptr, +[](Owner*, std::uint64_t) noexcept -> lease_detail::ReleaseStatus {
            std::terminate();
        }, key, identifier};
        resource_.hasIdentifier = true;
        resource_.retainedStorage = storage;
        resource_.retainedRelease = release;
    }

    /// Retain storage whose handle and name can be consumed independently.
    void armRetainedPhased(void* storage, typename Resource::PhasedRelease release,
        lease_detail::ResourceKey key, std::uint64_t identifier,
        const char* text, std::size_t capacity) noexcept
    {
        if (!storage || !release || !text || capacity == 0)
            std::terminate();
        resource_ = {nullptr, +[](Owner*, std::uint64_t) noexcept -> lease_detail::ReleaseStatus {
            std::terminate();
        }, key, identifier};
        resource_.hasIdentifier = true;
        resource_.retainedStorage = storage;
        resource_.phasedRelease = release;
        resource_.retainedText = text;
        resource_.retainedCapacity = capacity;
    }
    // The checked start first arms the parent alone. Until the child succeeds
    // any return or budget failure still unwinds the parent exactly once.
    bool canAcquireChild(Owner* owner) const noexcept
    {
        return resource_.owner == owner && resource_.release && !resource_.parentRelease &&
            !resource_.childRelease && !resource_.retainedRelease && !resource_.phasedRelease;
    }
    void armChild(Owner* owner, typename Resource::Release release, lease_detail::ResourceKey key,
                  std::uint64_t identifier) noexcept
    {
        if (!canAcquireChild(owner) || !identifier)
            std::terminate();
        resource_ = {owner, release, key, identifier, resource_.release};
        resource_.hasIdentifier = true;
    }
    void armOwnedChild(Owner* owner, void* child, typename Resource::ChildRelease release) noexcept
    {
        if (!canAcquireChild(owner) || !child || !release)
            std::terminate();
        resource_.child = child;
        resource_.childRelease = release;
    }

    // The checked operation registry owns the parent ticket. Reuse the
    // paired frame layout without granting this lease a parent destructor.
    void armDependentChild(Owner* owner, void* child, typename Resource::ChildRelease release) noexcept
    {
        if (!canAcquire() || !owner)
            std::terminate();
        arm(owner, [](Owner*, std::uint64_t) noexcept -> lease_detail::ReleaseStatus {
            return {false, 0};
        }, {});
        armOwnedChild(owner, child, release);
    }

    // An independent factory has no child enum. Reuse that storage for
    // comparison only, without retaining a dereferenceable parent pointer.
    template<class Handle>
    void rememberSource(Handle* handle) noexcept
    {
        static_assert(sizeof(std::uintptr_t) <= sizeof(resource_.enumBits));
        if (!resource_.owner || resource_.child || resource_.enumType || publish_)
            std::terminate();
        resource_.enumBits = reinterpret_cast<std::uintptr_t>(handle);
        resource_.enumType = &lease_detail::enumIdentity<Handle*>;
    }

    /// Keep one typed acquisition fact with the resource that selected it.
    template<class Enum>
    bool rememberEnum(Enum value) noexcept
    {
        static_assert(std::is_enum_v<Enum> && sizeof(Enum) <= sizeof(resource_.enumBits));
        if (!resource_.child || resource_.enumType || publish_)
            return false;
        std::memcpy(&resource_.enumBits, &value, sizeof(value));
        resource_.enumType = &lease_detail::enumIdentity<Enum>;
        return true;
    }

    void publish() noexcept { publish_ = true; }
};

template<class Owner, auto Acquisition, auto Release>
class NativeLeaseFrame {
    friend class NativeLeaseOwner<Owner, Acquisition, Release>;
    using Resource = lease_detail::Resource<Owner>;

    explicit NativeLeaseFrame(Resource& resource) noexcept : resource_(resource) {}
    NativeLeaseFrame(const NativeLeaseFrame&) = delete;
    NativeLeaseFrame& operator=(const NativeLeaseFrame&) = delete;

    Resource& resource_;
    bool end_ = false;
    bool childLost_ = false;
    bool retainParent_ = false;

public:
    // Called by the checked generated entry.
    Owner* owner() const noexcept { return resource_.owner; }
    void* child() const noexcept { return resource_.child; }

    template<class Handle>
    bool matchesSource(Handle* handle) const noexcept
    {
        return handle && resource_.enumType == &lease_detail::enumIdentity<Handle*> &&
            resource_.enumBits == reinterpret_cast<std::uintptr_t>(handle);
    }

    template<class Enum>
    std::optional<Enum> readEnum() const noexcept
    {
        static_assert(std::is_enum_v<Enum> && sizeof(Enum) <= sizeof(resource_.enumBits));
        if (!resource_.child || resource_.enumType != &lease_detail::enumIdentity<Enum>)
            return std::nullopt;
        Enum value;
        std::memcpy(&value, &resource_.enumBits, sizeof(value));
        return value;
    }
    std::uint64_t identifier() const noexcept { return resource_.identifier; }
    bool handleActive() const noexcept { return resource_.handleActive(); }
    bool storageActive() const noexcept { return resource_.storageActive(); }
    const char* retainedText() const noexcept { return resource_.retainedText; }
    std::size_t retainedCapacity() const noexcept { return resource_.retainedCapacity; }
    std::optional<lease_detail::ReleaseStatus> releaseHandle() noexcept { return resource_.releaseHandle(); }
    std::optional<lease_detail::ReleaseStatus> releaseStorage() noexcept { return resource_.releaseStorage(); }
    bool commitStorage() noexcept { return resource_.commitStorage(); }

    /// One mapping belongs to the primary paired child, never to an address
    /// borrowed from another frame. Its typed cleanup retains both owners.
    template<class Child, auto Unmap>
    std::variant<NativeMappedBytes<Owner, Child, Unmap>*, RetainedSlotsError> mappedBytes()
    {
        using Storage = NativeMappedBytes<Owner, Child, Unmap>;
        if (!resource_.handleActive() || !resource_.child || !resource_.childRelease)
            return RetainedSlotsError::NotPublished;
        if (!resource_.retainedSlots) {
            auto storage = std::unique_ptr<Storage>(new (std::nothrow) Storage(
                resource_.owner, static_cast<Child*>(resource_.child)));
            if (!storage)
                return RetainedSlotsError::StorageUnavailable;
            resource_.retainedSlots = std::move(storage);
        }
        if (resource_.retainedSlots->schema() != &NativeMappedBytesStorage::identity)
            return RetainedSlotsError::WrongSchema;
        auto* storage = static_cast<NativeMappedBytesStorage*>(resource_.retainedSlots.get());
        if (storage->bindingSchema() != &Storage::bindingIdentity)
            return RetainedSlotsError::WrongSchema;
        return static_cast<Storage*>(storage);
    }

    /// A read-only view can only observe a committed allocation.
    template<class Handle, std::size_t Extent>
    std::variant<const NativeRetainedSlots<Handle, Extent>*, RetainedSlotsError> retainedSlots() const
    {
        return publishedStorage<NativeRetainedSlots<Handle, Extent>>();
    }

    template<class Handle, std::size_t Extent>
    std::variant<NativeRetainedSlots<Handle, Extent>*, RetainedSlotsError> retainedSlots()
    {
        return writableStorage<NativeRetainedSlots<Handle, Extent>>();
    }

    template<class Handle>
    std::variant<const NativeStagedSlot<Handle>*, RetainedSlotsError> stagedSlot() const
    {
        return publishedStorage<NativeStagedSlot<Handle>>();
    }

    template<class Handle>
    std::variant<NativeStagedSlot<Handle>*, RetainedSlotsError> stagedSlot()
    {
        return writableStorage<NativeStagedSlot<Handle>>();
    }

    /// Read a slot after its frame publishes the allocation. An index outside
    /// [0, Extent) returns InvalidIndex. An inactive lease or unpublished slot
    /// returns NotPublished. A different handle type or extent returns WrongSchema.
    template<class Handle, std::size_t Extent>
    std::variant<const NativeStagedSlot<Handle>*, RetainedSlotsError> stagedSlot(int index) const
    {
        if (index < 0 || static_cast<std::size_t>(index) >= Extent)
            return RetainedSlotsError::InvalidIndex;
        using Storage = NativeStagedSlots<Handle, Extent>;
        if (!resource_.handleActive() || !resource_.retainedSlots)
            return RetainedSlotsError::NotPublished;
        if (resource_.retainedSlots->schema() != &Storage::identity)
            return RetainedSlotsError::WrongSchema;
        const auto* slots = static_cast<const Storage*>(resource_.retainedSlots.get());
        const auto* slot = slots->published(static_cast<std::size_t>(index));
        if (!slot)
            return RetainedSlotsError::NotPublished;
        return slot;
    }

    /// Stage a slot for publication on successful frame completion. An index
    /// outside [0, Extent) returns InvalidIndex. An inactive lease returns
    /// NotPublished. The first write fixes the handle type and extent. Allocation
    /// failure returns StorageUnavailable and a schema mismatch returns WrongSchema.
    template<class Handle, std::size_t Extent>
    std::variant<NativeStagedSlot<Handle>*, RetainedSlotsError> stagedSlot(int index)
    {
        if (index < 0 || static_cast<std::size_t>(index) >= Extent)
            return RetainedSlotsError::InvalidIndex;
        using Storage = NativeStagedSlots<Handle, Extent>;
        const auto storage = writableStorage<Storage>();
        if (const auto* error = std::get_if<RetainedSlotsError>(&storage))
            return *error;
        return std::get<Storage*>(storage)->writable(static_cast<std::size_t>(index));
    }

private:
    template<class Storage>
    std::variant<const Storage*, RetainedSlotsError> publishedStorage() const
    {
        if (!resource_.handleActive() || !resource_.retainedSlots)
            return RetainedSlotsError::NotPublished;
        if (resource_.retainedSlots->schema() != &Storage::identity)
            return RetainedSlotsError::WrongSchema;
        const auto* slots = static_cast<const Storage*>(resource_.retainedSlots.get());
        if (!slots->isPublished())
            return RetainedSlotsError::NotPublished;
        return slots;
    }

    template<class Storage>
    std::variant<Storage*, RetainedSlotsError> writableStorage()
    {
        if (!resource_.handleActive())
            return RetainedSlotsError::NotPublished;
        if (!resource_.retainedSlots) {
            auto storage = std::unique_ptr<Storage>(new (std::nothrow) Storage);
            if (!storage)
                return RetainedSlotsError::StorageUnavailable;
            resource_.retainedSlots = std::move(storage);
        }
        if (resource_.retainedSlots->schema() != &Storage::identity)
            return RetainedSlotsError::WrongSchema;
        return static_cast<Storage*>(resource_.retainedSlots.get());
    }

public:
    bool conflicts(Owner* owner, lease_detail::ResourceKey key) const noexcept
    {
        return resource_.conflicts(owner, key);
    }
    void end() noexcept { end_ = true; }
    int endAfterChildLoss(int outcome, bool retainParent = false) noexcept
    {
        childLost_ = true;
        retainParent_ = retainParent;
        return outcome;
    }
};

template<class Owner, auto Acquisition, auto Release>
class NativeLeaseOwner {
    friend class NativeTransferablePair<Owner, Acquisition, Release>;
    using Resource = lease_detail::Resource<Owner>;

public:
    using StartContext = NativeLeaseStart<Owner, Acquisition, Release>;
    using FrameContext = NativeLeaseFrame<Owner, Acquisition, Release>;

    class Token {
        friend class NativeLeaseOwner;

        explicit Token(std::uint64_t identity) noexcept : identity_(identity) {}
        std::uint64_t identity_;
    };

    struct StartResult {
        LeaseResult result;
        std::optional<Token> token = {};
    };

    static constexpr int WrongThread = -1;
    static constexpr int Stale = -4;
    static constexpr int Busy = -5;

    NativeLeaseOwner() = default;
    NativeLeaseOwner(const NativeLeaseOwner&) = delete;
    NativeLeaseOwner& operator=(const NativeLeaseOwner&) = delete;

    ~NativeLeaseOwner() noexcept
    {
        if (busy_ || (resource_.release && !onOwnerThread()))
            std::terminate();

        busy_ = true;
        resource_.close();
    }

    template<class Entry, class... Arguments>
        requires lease_detail::LeaseEntry<Entry, StartContext, Arguments...>
    StartResult start(Entry entry, Arguments&&... arguments) noexcept
    {
        if (!onOwnerThread())
            return {{WrongThread}};
        if (busy_ || resource_.release)
            return {{Busy}};

        Invocation invocation(busy_);
        StartContext context;
        const auto thread = pthread_self();
        static_assert(noexcept(entry(thread, &context, std::forward<Arguments>(arguments)...)));
        const int outcome = entry(thread, &context, std::forward<Arguments>(arguments)...);
        if (outcome == 0 && context.publish_ && context.resource_.release) {
            resource_ = std::exchange(context.resource_, {});
            identity_ = lease_detail::nextIdentity();
            discardedAllocation_ = false;
            return {{outcome}, Token(identity_)};
        }

        return {context.resource_.close(outcome)};
    }

    template<bool AllowParentCleanup = false, class Entry, class... Arguments>
        requires lease_detail::LeaseEntry<Entry, FrameContext, Arguments...>
    LeaseResult frame(Token token, Entry entry, Arguments&&... arguments) noexcept
    {
        if (const int status = check(token); status != 0)
            return {status};
        // A lost identifier cannot be used again, even through a borrowed view.
        // Only a cleanup frame with no resource access may run on the parent.
        if (resource_.parentOnly() && !AllowParentCleanup)
            return {Stale};

        Invocation invocation(busy_);
        discardedAllocation_ = false;
        FrameContext context(resource_);
        const auto thread = pthread_self();
        static_assert(noexcept(entry(thread, &context, std::forward<Arguments>(arguments)...)));
        const int outcome = entry(thread, &context, std::forward<Arguments>(arguments)...);
        if (resource_.retainedSlots && resource_.retainedSlots->hasPendingAllocation()) {
            if (outcome == 0 && !context.end_ && !context.childLost_) {
                resource_.retainedSlots->publish();
            } else {
                discardedAllocation_ = true;
                context.end_ = true;
            }
        }
        if (context.childLost_) {
            resource_.forgetLostChild();
            if (!context.retainParent_)
                return resource_.close(outcome);
        }
        if (context.end_ || outcome < 0)
            return resource_.close(outcome);

        return {outcome};
    }

    /// Check token liveness on the owner thread after a frame completes.
    bool active(Token token) const noexcept { return check(token) == 0; }

    /// Report an actually retired matching generation on its owner thread.
    /// Admission, busy and foreign-thread refusals do not imply retirement.
    bool retired(Token token) const noexcept
    {
        return onOwnerThread() && token.identity_ == identity_ && !resource_.release;
    }

    /// A positive final-frame status may be an ordinary cleanup diagnostic.
    /// Only an unpublished allocation turns that status into a failed frame.
    bool discardedAllocation(Token token) const noexcept
    {
        return retired(token) && discardedAllocation_;
    }

    /// Retained storage has an independent release status that must be admitted.
    bool requiresCleanupStatus(Token token) const noexcept
    {
        return check(token) == 0 && (resource_.retainedRelease || resource_.phasedRelease);
    }

    /// Borrow a resource identifier only while its owning lease is live.
    std::optional<std::uint64_t> identifier(Token token) const noexcept
    {
        if (check(token) != 0 || !resource_.hasIdentifier || !resource_.handleActive())
            return {};
        return resource_.identifier;
    }

    LeaseResult close(Token token) noexcept
    {
        if (const int status = check(token); status != 0)
            return {status};

        Invocation invocation(busy_);
        return resource_.close();
    }

private:
    class Invocation {
    public:
        explicit Invocation(bool& busy) noexcept : busy_(busy) { busy_ = true; }
        ~Invocation() { busy_ = false; }

    private:
        bool& busy_;
    };

    bool onOwnerThread() const noexcept
    {
        return thread_ == lease_detail::threadIdentity();
    }

    int check(Token token) const noexcept
    {
        if (!onOwnerThread())
            return WrongThread;
        if (busy_)
            return Busy;
        if (!resource_.release || token.identity_ != identity_)
            return Stale;

        return 0;
    }

    const std::uint64_t thread_ = lease_detail::threadIdentity();
    std::uint64_t identity_ = 0;
    Resource resource_;
    bool busy_ = false;
    bool discardedAllocation_ = false;
};

}
