// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Stream;
struct Allocator;
enum StreamKind { Binary, Text };
enum StreamStatus { Ready, Unavailable = -3 };
enum PeerStatus : unsigned long { PeersReady, PeersFailed = 1UL << 32 };
extern "C" PeerStatus FailedPeers(Stream*, unsigned*, Stream**);
struct Version {
    unsigned revision;
    const char* client;
};
struct Options {
    StreamKind kind;
    int mode;
    unsigned count;
    const char* const* names;
    const Version* version;
};

extern "C" StreamStatus Connect(const Options*, const Allocator*, Stream**);
extern "C" int Inspect(Stream*);
extern "C" int CountPeers(Stream*, unsigned*, Stream**);
extern "C" void Disconnect(Stream*, const Allocator*);
