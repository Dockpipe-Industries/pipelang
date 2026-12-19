// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryBorrowRequest.h"

struct BorrowParent;
struct BorrowChild;
enum BorrowStatus : unsigned long { BorrowFailed = 1UL << 32 };
extern "C" BorrowStatus FailedBorrow(BorrowParent*, const BorrowRequest*, BorrowChild**);
extern "C" BorrowParent* OpenBorrowParent(int);
extern "C" void CloseBorrowParent(BorrowParent*);
extern "C" void GetBorrowChild(BorrowParent*, unsigned, unsigned, BorrowChild**);
extern "C" int InspectBorrowChild(BorrowChild*);
extern "C" int RequestBorrowChild(BorrowParent*, const BorrowRequest*, BorrowChild**);
