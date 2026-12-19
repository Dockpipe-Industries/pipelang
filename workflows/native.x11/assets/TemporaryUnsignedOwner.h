// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct ProofParent;
extern "C" {
unsigned int OpenChild(ProofParent* parent, int mode);
int CloseChild(ProofParent* parent, unsigned int child);
int InspectChild(ProofParent* parent, unsigned int child);
}
