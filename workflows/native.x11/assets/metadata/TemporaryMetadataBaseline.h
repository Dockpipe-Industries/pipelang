// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
struct BaselineResource;
struct BaselineAllocator;
struct BaselineLeaf { int value; };
struct BaselineBranch { const BaselineLeaf* leaf; };
struct BaselineRoot { const BaselineBranch* branch; };
extern "C" int CreateBaseline(const BaselineRoot*, const BaselineAllocator*, BaselineResource**);
extern "C" void DestroyBaseline(BaselineResource*, const BaselineAllocator*);
