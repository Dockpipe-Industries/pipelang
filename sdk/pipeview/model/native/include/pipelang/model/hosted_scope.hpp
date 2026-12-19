// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "hosted_session.hpp"

#include <exception>
#include <memory>
#include <stop_token>
#include <string_view>
#include <thread>

namespace pipelang::native_app_v19 {

// The source receiver decides whether release is possible and how to
// abandon an unfinished claim. The facade only tracks its publication.
template<class Status, class Code>
class HostedScope {
protected:
    using Decode = Status (*)(const HostedValue&);

    HostedScope(const HostedModel& model, Decode decode, std::string_view finish,
        std::string_view dispose, const char* wrongThread, const char* reentrant)
        : session_(std::make_unique<HostedSession>(model, std::span<const HostedConstructorArgument>{})),
          decode_(decode), finish_(finish), dispose_(dispose), wrongThread_(wrongThread), reentrant_(reentrant)
    {
    }

    ~HostedScope() noexcept
    {
        if (!session_)
            return;
        if (owner_ != std::this_thread::get_id() || active_)
            std::terminate();
        // An unpublishable acquisition can also own partially acquired resources.
        if (!invoke(dispose_, {}).succeeded())
            std::terminate();
    }

public:
    HostedScope(const HostedScope&) = delete;
    HostedScope& operator=(const HostedScope&) = delete;

    Status acquire(std::string_view method, std::stop_token cancellation)
    {
        return invoke(method, cancellation);
    }

    Status finish(std::stop_token cancellation)
    {
        if (owner_ != std::this_thread::get_id())
            return Status::Failure(Code::WrongThread, wrongThread_);
        if (active_)
            return Status::Failure(Code::ReentrantCall, reentrant_);
        if (!session_)
            return Status::Success({});

        auto status = invoke(finish_, cancellation);
        if (status.succeeded())
            session_.reset();
        return status;
    }

private:
    Status invoke(std::string_view method, std::stop_token cancellation)
    {
        struct Reset {
            bool& active;
            ~Reset() { active = false; }
        } reset{active_};
        active_ = true;
        HostedStopToken token(cancellation);
        return decode_(session_->call(method, {token.token()}));
    }

    const std::thread::id owner_ = std::this_thread::get_id();
    std::unique_ptr<HostedSession> session_;
    Decode decode_;
    std::string_view finish_;
    std::string_view dispose_;
    const char* wrongThread_;
    const char* reentrant_;
    bool active_ = false;
};

}
