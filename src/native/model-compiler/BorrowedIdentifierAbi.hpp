// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>

namespace pipelang::models {

struct BorrowedIdentifierAbi {
    bool enabled = false;
    std::size_t outputWords = 0;
    std::size_t outputBytes = 0;
};

}
