// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/native/dependency_resource_v1.h>

#include <cstdint>
#include <array>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace pipelang::native_app_v19 {

class NativeDependencyResources final {
private:
    struct Entry {
        const void* type;
        void* resource;
        pipelang_dependency_resource_dispose_v1* dispose;
        bool leased;
        bool discarded = false;
        ~Entry();
    };

public:
    NativeDependencyResources() = default;
    explicit NativeDependencyResources(std::thread::id owner) : hostedOwner_(owner) {}

    ~NativeDependencyResources() { clear(); }
    bool empty() const noexcept;
    bool contains(std::int64_t ticket) const noexcept;
    void clear() noexcept;
    void discard(std::int64_t ticket) noexcept;
    void drainDiscarded() noexcept;

    class Call;

    // Keeps a provider resource private until its ticket reaches source code.
    class Publication {
    public:
        Publication() = default;
        ~Publication();
        Publication(const Publication&) = delete;
        Publication& operator=(const Publication&) = delete;
        void commit();

    private:
        friend class Call;
        NativeDependencyResources* owner_ = nullptr;
        std::int64_t ticket_ = 0;
    };

    class Call {
    public:
        Call(NativeDependencyResources&, const pipelang_dependency_request_v1&) noexcept;
        ~Call();
        Call(const Call&) = delete;
        Call& operator=(const Call&) = delete;

        std::int64_t publishedTicket(std::int64_t replyScalar) const noexcept
        {
            return published_ != 0 && replyScalar == published_ ? published_ : 0;
        }
        void commit(std::int64_t replyScalar) noexcept;
        void deferPublication(std::int64_t replyScalar, Publication& publication) noexcept;
        static bool executing(const NativeDependencyResources&) noexcept;
        static Call* active(const pipelang_dependency_request_v1*) noexcept;
        bool onHostedOwner() const noexcept
        {
            return owner_.hostedOwner_ == std::this_thread::get_id();
        }
        int pin(const void*, void*, pipelang_dependency_resource_dispose_v1*);
        bool publish(const void*, void*, pipelang_dependency_resource_dispose_v1*, std::int64_t*);
        void* borrow(const void*);
        pipelang_dependency_peer_v1 borrowPeer(const void*, std::int64_t);
        bool hasCompletedResourceOperation() const noexcept { return borrowed_ != 0 && published_ == 0; }
        bool retiredBorrow() const noexcept { return retire_ && hasCompletedResourceOperation(); }
        void retire() noexcept { retire_ = true; }

    private:
        static thread_local Call* active_;
        NativeDependencyResources& owner_;
        const pipelang_dependency_request_v1& request_;
        Call* previous_;
        std::int64_t published_ = 0;
        std::int64_t borrowed_ = 0;
        // Linked starts can admit two pinned siblings and two call-only views.
        std::array<std::int64_t, 4> peers_{};
        std::size_t peerCount_ = 0;
        bool committed_ = false;
        bool retire_ = false;
    };

private:
    void finishPublication(std::int64_t ticket, bool commit);
    const std::thread::id hostedOwner_{};
    mutable std::mutex mutex_;
    using Pin = std::unique_ptr<void, pipelang_dependency_resource_dispose_v1*>;
    std::map<const void*, Pin> pins_;
    std::map<std::int64_t, std::unique_ptr<Entry>> entries_;
};

}
