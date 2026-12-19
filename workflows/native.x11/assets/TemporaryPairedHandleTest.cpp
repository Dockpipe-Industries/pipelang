// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryChild.h"
#include <pipelang/native_lease.hpp>
#include <cassert>
#include <thread>

struct Parent {};
struct Child {};

namespace {
Parent parent;
Child child;
bool parentLive = false;
bool childLive = false;
unsigned parentCloses = 0;
unsigned childCloses = 0;
}

extern "C" int OpenParent(int mode, Parent** output)
{
    assert(!parentLive && !childLive && !*output);
    *output = &parent;
    if (mode == 1)
        return 11;
    parentLive = true;
    return 0;
}

extern "C" int CloseParent(Parent* owner)
{
    assert(owner == &parent && parentLive && !childLive);
    parentLive = false;
    ++parentCloses;
    return 17;
}

extern "C" int Create(Parent* owner, const Request* request, const Allocator* allocator, Child** output)
{
    assert(parentLive && !childLive && owner == &parent);
    assert(request->source == owner && !allocator && !*output);
    if (request->mode == 3)
        return 0;
    *output = &child;
    if (request->mode == 2)
        return 13;
    childLive = true;
    return 0;
}

extern "C" void Destroy(Parent* owner, Child* item, const Allocator* allocator)
{
    assert(parentLive && childLive && !allocator);
    assert(owner == &parent && item == &child);
    childLive = false;
    ++childCloses;
}

extern "C" int InspectChild(Parent* owner, Child* item)
{
    assert(parentLive && childLive && owner == &parent && item == &child);
    return 42;
}

using Pair = pipelang::native::NativeLeaseOwner<Parent, &Create, &Destroy>;
extern "C" int start_pair(pthread_t, Pair::StartContext*, int) noexcept;
extern "C" int use_pair(pthread_t, Pair::FrameContext*, int) noexcept;

namespace {
Parent registry;
bool registered = false;
}

extern "C" unsigned long RegisterKey(Parent* owner)
{
    assert(owner == &registry && !registered);
    registered = true;
    return 37;
}

extern "C" int RemoveKey(Parent* owner, unsigned long key)
{
    assert(owner == &registry && key == 37 && registered);
    registered = false;
    return 0;
}

extern "C" int CreateFromView(Parent* owner, const ViewRequest* request, const Allocator* allocator, Child** output)
{
    assert(registered && request->owner == &registry && request->identifier == 37);
    assert(owner == &parent && parentLive && !childLive && !allocator && !*output);
    childLive = true;
    *output = &child;
    return 0;
}

using Registry = pipelang::native::NativeLeaseOwner<Parent, &RegisterKey, &RemoveKey>;
using BoundPair = pipelang::native::NativeLeaseOwner<Parent, &CreateFromView, &Destroy>;
extern "C" int view_source(pthread_t, Registry::StartContext*, Parent*) noexcept;
extern "C" int view_start(pthread_t, BoundPair::StartContext*, const Registry::FrameContext*, int) noexcept;

void verifyView()
{
    Registry keys;
    const auto opened = keys.start(view_source, &registry);
    assert(opened.token && registered);
    BoundPair bound;
    const auto start = [&](pthread_t, Registry::FrameContext* view) noexcept {
        assert(keys.close(*opened.token).outcome == Registry::Busy);
        const auto rejected = bound.start(view_start, view, 4);
        assert(!rejected.token && rejected.result.outcome == 12 && registered);
        const auto acquired = bound.start(view_start, view, 0);
        assert(acquired.token && parentLive && childLive);
        return 0;
    };
    assert(keys.frame(*opened.token, start).outcome == 0);
    assert(keys.close(*opened.token).cleanupStatus == 0);
    assert(keys.frame(*opened.token, start).outcome == Registry::Stale);
    assert(!registered && childLive);
}

struct Endpoint {};
struct Connection {};

namespace {
Endpoint endpoints[2];
Connection connection;
bool connected = false;
unsigned disconnects = 0;
}

extern "C" int Discover(Parent* source, unsigned int* count, Endpoint** values)
{
    assert(parentLive && childLive && source == &parent);
    assert(*count == 4);
    values[0] = &endpoints[0];
    values[1] = &endpoints[1];
    *count = 2;
    return 0;
}

extern "C" int ConnectEndpoint(Endpoint* endpoint, int mode, Connection** output)
{
    assert(parentLive && childLive && endpoint == &endpoints[1]);
    assert(!connected && !*output);
    *output = &connection;
    if (mode == 1)
        return 16;
    connected = true;
    return 0;
}

extern "C" void DisconnectEndpoint(Connection* value)
{
    assert(value == &connection && connected);
    connected = false;
    ++disconnects;
}

using Independent = pipelang::native::NativeLeaseOwner<Connection, &ConnectEndpoint, &DisconnectEndpoint>;
extern "C" int endpoint_start(pthread_t, Independent::StartContext*, const Pair::FrameContext*, int) noexcept;

void verifyEndpoint()
{
    Pair pair;
    const auto started = pair.start(start_pair, 0);
    assert(started.token);
    Independent owner;
    const auto create = [&](pthread_t, Pair::FrameContext* source) noexcept {
        assert(pair.close(*started.token).outcome == Pair::Busy);
        const auto failed = owner.start(endpoint_start, source, 1);
        assert(!failed.token && failed.result.outcome == 16 && !disconnects);
        const auto rollback = owner.start(endpoint_start, source, 2);
        assert(!rollback.token && rollback.result.outcome == 17 && disconnects == 1);
        const auto result = owner.start(endpoint_start, source, 0);
        assert(result.token && connected);
        const auto verifySource = [](pthread_t, Independent::FrameContext* frame) noexcept {
            assert(frame->matchesSource(&endpoints[1]));
            assert(!frame->matchesSource(&endpoints[0]));
            assert(!frame->matchesSource(&connection));
            return 0;
        };
        assert(owner.frame(*result.token, verifySource).outcome == 0);
        assert(owner.close(*result.token).outcome == 0);
        assert(!connected && disconnects == 2);
        assert(owner.close(*result.token).outcome == Independent::Stale);
        return 0;
    };
    assert(pair.frame(*started.token, create).outcome == 0);
    assert(pair.frame(*started.token, use_pair, 0).outcome == 42);
    assert(pair.close(*started.token).parentCleanupStatus == 17);
    assert(!parentLive && !childLive && disconnects == 2);
}

int main()
{
    {
        Pair pair;
        const auto refused = pair.start(start_pair, 1);
        assert(!refused.token && refused.result.outcome == 11);
        assert(parentCloses == 0 && childCloses == 0);

        const auto failed = pair.start(start_pair, 2);
        assert(!failed.token && failed.result.outcome == 13);
        assert(failed.result.cleanupStatus == 17);
        assert(parentCloses == 1 && childCloses == 0);

        const auto missing = pair.start(start_pair, 3);
        assert(!missing.token && missing.result.outcome == -2);
        assert(parentCloses == 2 && childCloses == 0);

        const auto early = pair.start(start_pair, 4);
        assert(!early.token && early.result.outcome == 12);
        assert(early.result.parentCleanupStatus == 17 && !early.result.cleanupStatus);
        assert(parentCloses == 3 && childCloses == 1);

        const auto started = pair.start(start_pair, 0);
        assert(started.token && parentLive && childLive);
        const auto token = *started.token;
        assert(pair.start(start_pair, 0).result.outcome == Pair::Busy);
        std::thread foreign([&] {
            assert(pair.frame(token, use_pair, 1).outcome == Pair::WrongThread);
        });
        foreign.join();
        for (int index = 0; index < 4096; ++index)
            assert(pair.frame(token, use_pair, 0).outcome == 42);

        const auto closed = pair.frame(token, use_pair, 1);
        assert(closed.outcome == 0 && closed.parentCleanupStatus == 17);
        assert(parentCloses == 4 && childCloses == 2);
        const auto reopened = pair.start(start_pair, 0);
        assert(reopened.token && pair.frame(token, use_pair, 0).outcome == Pair::Stale);
        const auto fault = pair.frame(*reopened.token, use_pair, 2);
        assert(fault.outcome == -2 && fault.parentCleanupStatus == 17);
        assert(parentCloses == 5 && childCloses == 3);
        assert(pair.start(start_pair, 0).token);
    }
    assert(!parentLive && !childLive);
    assert(parentCloses == 6 && childCloses == 4);
    verifyView();
    assert(parentCloses == 8 && childCloses == 6);
    verifyEndpoint();
}
