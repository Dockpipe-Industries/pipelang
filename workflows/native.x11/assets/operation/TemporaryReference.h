// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#define REF_A 17U
#define REF_B 29U

extern "C" {
int AcquireReference(unsigned int key);
void ReleaseReference(unsigned int key);
int ReferenceAcquisitions();
int ReferenceReleases();
int ReferenceLive();
}
