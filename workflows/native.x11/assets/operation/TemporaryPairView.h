// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "TemporaryPair.h"

struct BoundResource;
struct ViewBinding {
    PairOwner* parent;
    unsigned long child;
};

extern "C" int OpenView(const ViewBinding*, BoundResource**);
extern "C" void CloseView(BoundResource*);
