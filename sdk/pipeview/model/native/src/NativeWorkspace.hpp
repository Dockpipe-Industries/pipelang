// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "native_app_abi.hpp"

#include <pipelang/model/cancellation.hpp>

#include <memory>
#include <string_view>

namespace pipelang::native_app_v19 {

class NativeTextPool;

class NativeWorkspace {
public:
    NativeWorkspace();
    ~NativeWorkspace();

    model::Result<TextView> create(std::string_view scratch, const model::CancellationToken& cancellation,
                                   NativeTextPool& paths);
    model::Result<TextView> createDirectory(std::string_view workspace, std::string_view name,
                                            const model::CancellationToken& cancellation, NativeTextPool& paths);
    model::Result<TextView> dispose(std::string_view workspace);

private:
    struct Registry;
    std::unique_ptr<Registry> registry_;
};

}
