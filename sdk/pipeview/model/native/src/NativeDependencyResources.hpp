// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/native/dependency_resource_v1.h>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>

namespace pipelang::native_app_v19 {

class NativeDependencyResources final {
private:
    struct Entry {
        const void* type;
        void* resource;
        pipelang_dependency_resource_dispose_v1* dispose;
        bool leased;
        ~Entry();
    };

public:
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

        void commit(std::int64_t replyScalar) noexcept;
        void deferPublication(std::int64_t replyScalar, Publication& publication) noexcept;
        static Call* active(const pipelang_dependency_request_v1*) noexcept;
        bool publish(const void*, void*, pipelang_dependency_resource_dispose_v1*, std::int64_t*);
        void* borrow(const void*);
        bool hasCompletedResourceOperation() const noexcept { return borrowed_ != 0 && published_ == 0; }
        void retire() noexcept { retire_ = true; }

    private:
        static thread_local Call* active_;
        NativeDependencyResources& owner_;
        const pipelang_dependency_request_v1& request_;
        Call* previous_;
        std::int64_t published_ = 0;
        std::int64_t borrowed_ = 0;
        bool committed_ = false;
        bool retire_ = false;
    };

private:
    void finishPublication(std::int64_t ticket, bool commit);
    std::mutex mutex_;
    std::map<std::int64_t, std::unique_ptr<Entry>> entries_;
};

}
