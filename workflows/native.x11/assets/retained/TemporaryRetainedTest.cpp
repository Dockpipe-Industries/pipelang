// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryRetained.h"
#include <pipelang/checked_operation.hpp>
#include <pipelang/native_lease.hpp>
#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using Owner = pipelang::native::NativeLeaseOwner<void, &RetainedAcquire, &RetainedClose>;
namespace checked = pipelang::native::checked;
extern "C" int retained_start(pthread_t, Owner::StartContext *, checked::ByteView) noexcept;
extern "C" int retained_frame(pthread_t, Owner::FrameContext *, int) noexcept;
extern "C" void pipelang_dependency_v1_retained_start_op(const checked::Request *, checked::Reply *);
extern "C" void pipelang_dependency_v1_retained_frame_op(const checked::Request *, checked::Reply *);
extern "C" void pipelang_dependency_v1_retained_unsafe_op(const checked::Request *, checked::Reply *);
namespace {
char *retained = nullptr;
bool open = false;
int mode = 0;
std::vector<int> calls;
bool acceptPublication = true;
void *published = nullptr;
const void *publishedType = nullptr;
pipelang_dependency_resource_dispose_v1 *publishedDispose = nullptr;
bool retired = false;
checked::ByteView text(const char *value)
{
    return {value, static_cast<unsigned int>(std::strlen(value) + 1)};
}
std::int32_t cancelled(const void *)
{
    return 1;
}
std::int32_t notCancelled(const void *)
{
    return 0;
}
void reset()
{
    assert(!open && !retained);
    calls.clear();
}

void drain()
{
    assert(retired && published && publishedDispose);
    publishedDispose(published);
    published = nullptr;
    publishedType = nullptr;
    publishedDispose = nullptr;
    retired = false;
}
}

extern "C" int32_t pipelang_dependency_publish_v1(const checked::Request *, const void *type,
    void *resource, pipelang_dependency_resource_dispose_v1 *dispose, int64_t *ticket)
{
    assert(!published);
    if (!acceptPublication)
        return 0;
    published = resource;
    publishedType = type;
    publishedDispose = dispose;
    *ticket = 42;
    return 1;
}
extern "C" void *pipelang_dependency_borrow_v1(const checked::Request *request, const void *type)
{
    return request->scalar == 42 && publishedType == type && !retired ? published : nullptr;
}
extern "C" void pipelang_dependency_retire_v1(const checked::Request *)
{
    assert(published && !retired);
    retired = true;
}
extern "C" int RetainedAcquire(char *name)
{
    assert(!open && !retained);
    const std::string input(name);
    if (input == "fail") {
        calls.push_back(0);
        return RetainedFailure;
    }
    mode = 0;
    if (input == "early")
        mode = 1;
    else if (input == "budget")
        mode = 2;
    else if (input == "cancel")
        mode = 3;
    else if (input == "packet")
        mode = 4;
    else if (input == "closefail")
        mode = 5;
    else if (input == "removefail")
        mode = 6;
    else if (input == "bothfail")
        mode = 7;
    std::memcpy(name, "retained-value", 15);
    retained = name;
    open = true;
    calls.push_back(1);
    return 0;
}
extern "C" int RetainedClose(int handle)
{
    assert(handle == 0 && open && retained && std::strcmp(retained, "retained-value") == 0);
    open = false;
    calls.push_back(2);
    return mode == 5 || mode == 7 ? -7 : 0;
}
extern "C" int RetainedRemove(const char *name)
{
    assert(!open && name == retained && std::strcmp(name, "retained-value") == 0);
    retained = nullptr;
    calls.push_back(3);
    return mode == 6 || mode == 7 ? 9 : 0;
}
extern "C" int RetainedMode(int handle)
{
    assert(handle == 0 && open && retained && std::strcmp(retained, "retained-value") == 0);
    return mode;
}
int main()
{
    for (const char *scenario : {"normal", "closefail", "removefail", "bothfail"}) {
        reset();
        Owner owner;
        const auto started = owner.start(retained_start, text(scenario));
        assert(started.token && started.result.outcome == 0 && owner.requiresCleanupStatus(*started.token));
        std::array<unsigned char, 4096> overwritten{};
        overwritten.fill(0x7f);
        assert(retained && std::strcmp(retained, "retained-value") == 0);
        assert(owner.frame(*started.token, retained_frame, 1).outcome == mode);
        const auto closed = owner.frame(*started.token, retained_frame, 0);
        assert(closed.outcome == 0 && closed.cleanupStatus == (mode == 5 || mode == 7 ? -7 : 0));
        assert(closed.parentCleanupStatus == (mode == 6 || mode == 7 ? 9 : 0));
        assert(calls == std::vector<int>({1, 2, 3}) && !retained && !open);
        assert(owner.close(*started.token).outcome == Owner::Stale);
    }
    for (const char *scenario : {"early", "budget", "cancel", "packet"}) {
        reset();
        checked::Request request{};
        request.request_size = sizeof(request);
        request.reply_size = sizeof(checked::Reply);
        request.cancelled = cancelled;
        checked::Reply reply{PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
        checked::OperationScope operation(&request, &reply);
        Owner owner;
        const auto started = owner.start(retained_start, text(scenario));
        const std::array<int, 5> expected{0, 17, -3, 19, -2};
        assert(!started.token && started.result.outcome == expected[mode]);
        assert(started.result.cleanupStatus == 0 && started.result.parentCleanupStatus == 0);
        assert(calls == std::vector<int>({1, 2, 3}) && !retained && !open);
    }
    reset();
    {
        Owner abandoned;
        assert(abandoned.start(retained_start, text("normal")).token);
    }
    assert(calls == std::vector<int>({1, 2, 3}) && !retained && !open);
    reset();
    Owner refused;
    const auto failed = refused.start(retained_start, text("fail"));
    assert(!failed.token && failed.result.outcome == 7 && calls == std::vector<int>{0});
    reset();
    checked::Request request{};
    request.request_size = sizeof(request);
    request.reply_size = sizeof(checked::Reply);
    const auto path = text("bothfail");
    request.cancelled = notCancelled;
    request.bytes = static_cast<const unsigned char *>(path.data);
    request.size = path.length;
    checked::Reply reply{};
    acceptPublication = false;
    pipelang_dependency_v1_retained_start_op(&request, &reply);
    assert(reply.scalar == checked::unavailable && !published && !retained && !open);
    assert(calls == std::vector<int>({1, 2, 3}));
    reset();
    acceptPublication = true;
    pipelang_dependency_v1_retained_start_op(&request, &reply);
    assert(reply.outcome == PIPELANG_DEPENDENCY_SUCCESS_V1 && reply.scalar == 42 && open && retained);
    std::array<unsigned char, 4> command{};
    request.scalar = 42;
    request.bytes = command.data();
    request.size = command.size();
    request.output = nullptr;
    request.output_capacity = 0;
    pipelang_dependency_v1_retained_unsafe_op(&request, &reply);
    assert(reply.outcome == PIPELANG_DEPENDENCY_FAILURE_V1 && open && retained && !retired);
    assert(reply.scalar == checked::invalidOutcome && reply.size == 0);
    assert(calls == std::vector<int>{1});
    std::array<unsigned char, 4> cleanup{};
    request.output = cleanup.data();
    request.output_capacity = cleanup.size();
    pipelang_dependency_v1_retained_frame_op(&request, &reply);
    assert(reply.outcome == PIPELANG_DEPENDENCY_SUCCESS_V1 && reply.scalar == -7 && reply.size == 4);
    int second = 0;
    std::memcpy(&second, cleanup.data(), sizeof(second));
    assert(second == 9 && calls == std::vector<int>({1, 2, 3}) && retired && !retained && !open);
    drain();
    std::cout << "Retained construction storage survives publication and every rollback; ordered releases run once.\n";
}
