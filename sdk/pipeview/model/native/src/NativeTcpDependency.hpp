// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NativeTcp.hpp"

#include <pipelang/native/tcp_handoff_v1.h>

namespace pipelang::native_app_v19 {

class NativeTcpDependency final {
public:
    NativeTcpDependency(NativeTcp& tcp, const pipelang_dependency_request_v1& request) noexcept;
    ~NativeTcpDependency();

    NativeTcpDependency(const NativeTcpDependency&) = delete;
    NativeTcpDependency& operator=(const NativeTcpDependency&) = delete;

    static std::int32_t take(const pipelang_dependency_request_v1* request, std::int64_t ticket,
                             std::int32_t* descriptor, std::int64_t* deadline) noexcept;

    bool consumedRequestTicket() const noexcept { return consumedRequestTicket_; }

private:
    static thread_local NativeTcpDependency* active_;

    NativeTcp& tcp_;
    const pipelang_dependency_request_v1& request_;
    NativeTcpDependency* previous_;
    bool consumedRequestTicket_ = false;
};

}
