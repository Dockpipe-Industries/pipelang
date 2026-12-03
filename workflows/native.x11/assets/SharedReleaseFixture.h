// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct ProofSlots;

extern "C" {
int ProofAcquirePrimary(ProofSlots* owner, int slot);
int ProofAcquireSecondary(ProofSlots* owner, int slot);
void ProofReleaseSlot(ProofSlots* owner, int slot, bool flush, double amount);
}
