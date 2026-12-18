// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

namespace pipelang::native {

enum class RetainedSlotsError {
    WrongSchema,
    StorageUnavailable,
    InvalidCount,
    AlreadyAllocated,
    MalformedSuccess,
    NotPublished,
    InvalidIndex
};

}
