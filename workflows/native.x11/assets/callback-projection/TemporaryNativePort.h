// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/native_host.hpp>

namespace callback_projection_proof {
class TemporaryNativePort final : public pipelang::native_app_v19::HostedService {
public:
    using Reply = pipelang::model::Result<pipelang::native_app_v19::HostedServiceValue>;

    std::string_view interfaceName() const noexcept override
    {
        return "CallbackProjectionProof.ProbePort";
    }

    Reply invoke(std::string_view, std::span<const pipelang::native_app_v19::HostedServiceValue>) override
    {
        return Reply::Failure("unused probe port");
    }
};
}
