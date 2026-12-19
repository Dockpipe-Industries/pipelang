// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Parent;
struct Child;
struct Allocator;
struct Request {
    Parent* source;
    int mode;
};

extern "C" int OpenParent(int mode, Parent** parent);
extern "C" int CloseParent(Parent* parent);
extern "C" int Create(Parent* parent, const Request* request, const Allocator* allocator, Child** child);
extern "C" void Destroy(Parent* parent, Child* child, const Allocator* allocator);
extern "C" int InspectChild(Parent* parent, Child* child);
extern "C" int InspectParent(Parent* parent);
extern "C" int DependentStats(int field);
