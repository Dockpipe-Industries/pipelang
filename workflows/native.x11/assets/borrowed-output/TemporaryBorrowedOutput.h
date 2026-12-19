// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct BorrowParent;
struct BorrowChild;
extern "C" BorrowParent* OpenBorrowParent(int);
extern "C" void CloseBorrowParent(BorrowParent*);
extern "C" void GetBorrowChild(BorrowParent*, unsigned, unsigned, BorrowChild**);
extern "C" int InspectBorrowChild(BorrowChild*);
