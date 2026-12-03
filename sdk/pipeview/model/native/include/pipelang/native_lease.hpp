// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <atomic>
#include <cstdint>
#include <exception>
#include <limits>
#include <optional>
#include <pthread.h>
#include <utility>

namespace pipelang::native {

struct LeaseResult {
    int outcome;
    std::optional<int> cleanupStatus = {};
};

namespace lease_detail {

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
    using Release = ReleaseStatus (*)(Owner*) noexcept;

    Owner* owner = nullptr;
    Release release = nullptr;
    ResourceKey key;

    bool conflicts(Owner* candidate, ResourceKey candidateKey) const noexcept
    {
        return release && owner == candidate && key.overlaps(candidateKey);
    }

    std::optional<int> close() noexcept
    {
        const auto callback = std::exchange(release, nullptr);
        const auto address = std::exchange(owner, nullptr);
        if (callback) {
            const auto status = callback(address);
            if (status.reported)
                return status.value;
        }

        return {};
    }
};

}

template<class Owner, auto Acquisition, auto Release>
class NativeLeaseOwner;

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
    void arm(Owner* owner, typename Resource::Release release, lease_detail::ResourceKey key) noexcept
    {
        resource_ = {owner, release, key};
    }
    void publish() noexcept { publish_ = true; }
};

template<class Owner, auto Acquisition, auto Release>
class NativeLeaseFrame {
    friend class NativeLeaseOwner<Owner, Acquisition, Release>;
    using Resource = lease_detail::Resource<Owner>;

    explicit NativeLeaseFrame(const Resource& resource) noexcept : resource_(resource) {}
    NativeLeaseFrame(const NativeLeaseFrame&) = delete;
    NativeLeaseFrame& operator=(const NativeLeaseFrame&) = delete;

    const Resource& resource_;
    bool end_ = false;

public:
    // Called by the checked generated entry.
    Owner* owner() const noexcept { return resource_.owner; }
    bool conflicts(Owner* owner, lease_detail::ResourceKey key) const noexcept
    {
        return resource_.conflicts(owner, key);
    }
    void end() noexcept { end_ = true; }
};

template<class Owner, auto Acquisition, auto Release>
class NativeLeaseOwner {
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
            return {{outcome}, Token(identity_)};
        }

        return {{outcome, context.resource_.close()}};
    }

    template<class Entry, class... Arguments>
    LeaseResult frame(Token token, Entry entry, Arguments&&... arguments) noexcept
    {
        if (const int status = check(token); status != 0)
            return {status};

        Invocation invocation(busy_);
        FrameContext context(resource_);
        const auto thread = pthread_self();
        static_assert(noexcept(entry(thread, &context, std::forward<Arguments>(arguments)...)));
        const int outcome = entry(thread, &context, std::forward<Arguments>(arguments)...);
        if (context.end_ || outcome < 0)
            return {outcome, resource_.close()};

        return {outcome};
    }

    LeaseResult close(Token token) noexcept
    {
        if (const int status = check(token); status != 0)
            return {status};

        Invocation invocation(busy_);
        return {0, resource_.close()};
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
};

}
