// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Parent;
struct Child;
struct Allocator;
struct Request {
    Parent* source;
    int mode;
};

extern "C" int Create(Parent*, const Request*, const Allocator*, Child**);
extern "C" void Destroy(Parent*, Child*, const Allocator*);

extern "C" int OpenParent(int, Parent**);
extern "C" int CloseParent(Parent*);
extern "C" int InspectChild(Parent*, Child*);

struct ViewRequest {
    Parent* owner;
    unsigned long identifier;
};

extern "C" unsigned long RegisterKey(Parent*);
extern "C" int RemoveKey(Parent*, unsigned long);
extern "C" int CreateFromView(Parent*, const ViewRequest*, const Allocator*, Child**);

struct Endpoint;
struct Connection;

extern "C" int Discover(Parent*, unsigned int*, Endpoint**);
extern "C" int ConnectEndpoint(Endpoint*, int, Connection**);
extern "C" void DisconnectEndpoint(Connection*);
