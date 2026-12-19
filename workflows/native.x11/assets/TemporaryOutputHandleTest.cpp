// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryOutputHandle.h"
#include <cassert>
#include <cstring>
#include <pthread.h>
#include <pipelang/native_lease.hpp>
#include <thread>

struct Stream {
    int value = 42;
};
namespace {
Stream session;
unsigned releases = 0;
bool open = false;
}

extern "C" StreamStatus Connect(const Options* options, const Allocator* allocator, Stream** output)
{
    assert(!open && !allocator && !*output && options->kind == Text);
    assert(options->version && options->version->revision == 9);
    assert(std::strcmp(options->version->client, "proof") == 0);
    assert(options->count == 2 && options->names);
    assert(std::strcmp(options->names[0], "sample") == 0);
    assert(std::strcmp(options->names[1], "buffered") == 0);
    if (options->mode == 3)
        return Ready;
    *output = &session;
    // Failure does not grant ownership even when the slot is non-null.
    if (options->mode == 2)
        return Unavailable;
    open = true;
    return Ready;
}

extern "C" void Disconnect(Stream* stream, const Allocator* allocator)
{
    assert(!allocator && open && stream == &session);
    open = false;
    ++releases;
}

extern "C" int CountPeers(Stream* stream, unsigned* count, Stream** peers)
{
    assert(open && stream == &session && count);
    if (!peers) {
        *count = 3;
        return 0;
    }
    assert(*count <= 3);
    if (*count == 0)
        return 7;
    if (*count == 1) {
        // StreamFrame reserves three slots but requests just one. Keep both
        // rows valid so only the returned count can invalidate this fill.
        peers[0] = stream;
        peers[1] = stream;
        *count = 2;
        return 0;
    }
    if (*count == 2) {
        peers[0] = stream;
        peers[1] = nullptr;
        return 0;
    }
    for (unsigned index = 0; index < *count; ++index)
        peers[index] = stream;
    return 0;
}

extern "C" PeerStatus FailedPeers(Stream* stream, unsigned* count, Stream** peers)
{
    assert(open && stream == &session && count && *count == 3 && peers);
    peers[0] = stream;
    *count = 1;
    return PeersFailed;
}

extern "C" int Inspect(Stream* stream)
{
    assert(open && stream == &session);
    return stream->value;
}

extern "C" int output_handle(pthread_t, int, int*) noexcept;

using StreamOwner = pipelang::native::NativeLeaseOwner<Stream, &Connect, &Disconnect>;
extern "C" int start_stream(pthread_t, StreamOwner::StartContext*, int) noexcept;
extern "C" int frame_stream(pthread_t, StreamOwner::FrameContext*, int) noexcept;

void testRetainedHandle()
{
    releases = 0;
    StreamOwner owner;
    const auto denied = owner.start(start_stream, 2);
    assert(!denied.token && denied.result.outcome == 7 && releases == 0);
    const auto empty = owner.start(start_stream, 3);
    assert(!empty.token && empty.result.outcome == -2 && releases == 0);
    const auto early = owner.start(start_stream, 1);
    assert(!early.token && early.result.outcome == 8 && releases == 1);
    const auto fault = owner.start(start_stream, 4);
    assert(!fault.token && fault.result.outcome == -2 && releases == 2);

    const auto started = owner.start(start_stream, 0);
    assert(started.token && open && releases == 2);
    const auto token = *started.token;
    assert(owner.start(start_stream, 0).result.outcome == StreamOwner::Busy);
    std::thread foreign([&] {
        assert(owner.frame(token, frame_stream, 1).outcome == StreamOwner::WrongThread);
    });
    foreign.join();
    assert(owner.frame(token, frame_stream, 0).outcome == 42);
    assert(owner.frame(token, frame_stream, 1).outcome == 0 && releases == 3);
    assert(owner.frame(token, frame_stream, 1).outcome == StreamOwner::Stale);

    const auto reopened = owner.start(start_stream, 0);
    assert(reopened.token && open && releases == 3);
    assert(owner.frame(token, frame_stream, 1).outcome == StreamOwner::Stale);
    assert(owner.frame(*reopened.token, frame_stream, 2).outcome == -2);
    assert(!open && releases == 4);
    assert(owner.start(start_stream, 0).token);
}

int main()
{
    int code = 0;
    const auto owner = pthread_self();
    assert(output_handle(owner, 0, &code) == 0 && code == 42 && releases == 1);
    assert(output_handle(owner, 1, &code) == 0 && code == 42 && releases == 2);
    assert(output_handle(owner, 2, &code) == 0 && code == -3 && releases == 2);
    assert(output_handle(owner, 3, &code) == -2 && code == -3 && releases == 2);
    assert(output_handle(owner, 4, &code) == -2 && code == -3 && releases == 3);
    assert(!open);
    testRetainedHandle();
    assert(!open && releases == 5);
    for (int command = 3; command <= 8; ++command) {
        StreamOwner owner;
        const auto started = owner.start(start_stream, 0);
        assert(started.token && open);
        const auto before = releases;
        assert(owner.frame(*started.token, frame_stream, command).outcome == -2);
        assert(!open && releases == before + 1);
        assert(owner.frame(*started.token, frame_stream, 1).outcome == StreamOwner::Stale);
    }
}
