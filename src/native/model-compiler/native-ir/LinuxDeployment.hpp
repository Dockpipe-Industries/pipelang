// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../support/support.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <string_view>

namespace pipelang::models::native_ir {

// A deployment binds an application to a board-specific link kit. Its
// instruction selection and calling convention come from the Linux backend.
struct LinuxDeployment {
    std::string_view id;
    std::string_view board;
    std::string_view backend;
    std::span<const std::string_view> services;

    bool supports(std::string_view service) const
    {
        return std::find(services.begin(), services.end(), service) != services.end();
    }

    std::string manifestEntryDigest() const
    {
        const tools::Json entry = {
            {"protocol", "pipelang.linux-deployment.v1"},
            {"id", id},
            {"board", board},
            {"backend", backend}
        };
        return tools::sha256(tools::canonical(entry));
    }
};

inline const LinuxDeployment* linuxDeployment(std::string_view id)
{
    static constexpr std::string_view applicationServices[]{"filesystem", "network", "process"};
    static constexpr std::array deployments{
        LinuxDeployment{"industrial-x64", "industrial-ipc", "linux-x64", applicationServices},
        LinuxDeployment{"linux-a64-board", "pi-4", "linux-arm64", applicationServices},
        LinuxDeployment{"rv64-linux-board", "visionfive-2", "linux-rv64gc-hosted", applicationServices}
    };
    for (const auto& deployment : deployments)
        if (deployment.id == id)
            return &deployment;
    return nullptr;
}

}
