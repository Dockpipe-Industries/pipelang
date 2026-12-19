// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

namespace pipelang::native {

/// Private data owned by one native resource. Destroy the resource before
/// discarding these non-owning addresses; only the parent releases C objects.
class NativeRetainedSlotsStorage {
public:
    virtual ~NativeRetainedSlotsStorage() = default;
    virtual const void* schema() const noexcept = 0;
    virtual bool hasPendingAllocation() const noexcept = 0;
    virtual void publish() noexcept = 0;
};

}
