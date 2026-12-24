// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "WorkspaceHandle.hpp"
#include <string>

namespace pipelang::native_app_v19::windows_workspace {

struct OwnedDirectory {
    std::string path;
    Handle root;

    /// Remove entries under the held root within the depth and entry limits,
    /// then mark the root for deletion. Return null on success. An error can
    /// leave a partially cleared directory whose held handle permits a retry.
    const char* remove() const;
};

}
