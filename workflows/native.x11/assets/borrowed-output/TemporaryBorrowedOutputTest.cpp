// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryBorrowedOutput.h"
#include "TemporaryBorrowParent.h"
#include "TemporaryBorrowChild.h"
#include <pipelang/native_lease.hpp>

#include <cassert>
#include <thread>

namespace {
BorrowParent parent;
BorrowChild child;
bool open = false;
unsigned closes = 0;
unsigned queries = 0;
unsigned inspections = 0;
unsigned requests = 0;
}

extern "C" BorrowParent* OpenBorrowParent(int mode)
{
    assert(!open);
    if (mode == 1)
        return nullptr;
    open = true;
    ++parent.generation;
    child.generation = parent.generation;
    return &parent;
}

extern "C" void CloseBorrowParent(BorrowParent* value)
{
    assert(value == &parent && open);
    open = false;
    ++closes;
}

extern "C" void GetBorrowChild(BorrowParent* value, unsigned family, unsigned index, BorrowChild** output)
{
    assert(open && value == &parent && output && !*output && index == 0);
    ++queries;
    if (family == 1)
        return;
    *output = &child;
}

extern "C" int InspectBorrowChild(BorrowChild* value)
{
    assert(open && value == &child && value->generation == parent.generation);
    ++inspections;
    return value->value;
}

extern "C" int RequestBorrowChild(BorrowParent* value, const BorrowRequest* request, BorrowChild** output)
{
    assert(open && value == &parent && request && request->count == 1);
    assert(output && !*output);
    ++requests;
    if (request->mode != 1)
        *output = &child;
    if (request->mode == 2 || request->mode == 3)
        return -71;
    return 0;
}

extern "C" BorrowStatus FailedBorrow(BorrowParent* value, const BorrowRequest* request, BorrowChild** output)
{
    const auto result = RequestBorrowChild(value, request, output);
    assert(result == 0);
    assert(*output == &child);
    return BorrowFailed;
}

using Owner = pipelang::native::NativeLeaseOwner<BorrowParent, &OpenBorrowParent, &CloseBorrowParent>;
extern "C" int borrowed_Start(pthread_t, Owner::StartContext*, int) noexcept;
extern "C" int borrowed_Frame(pthread_t, Owner::FrameContext*, int, int*) noexcept;
extern "C" int borrowed_Status(pthread_t, Owner::FrameContext*, int, int*) noexcept;
extern "C" int borrowed_Stop(pthread_t, Owner::FrameContext*) noexcept;

int main()
{
    Owner owner;
    const auto denied = owner.start(borrowed_Start, 1);
    assert(!denied.token && !open && queries == 0);
    const auto started = owner.start(borrowed_Start, 0);
    assert(started.token && open);
    const auto token = *started.token;
    int code = 17;
    assert(owner.frame(token, borrowed_Frame, 0, &code).outcome == 0 && code == 43);
    assert(queries == 1 && inspections == 1 && closes == 0);

    code = 17;
    assert(owner.frame(token, borrowed_Frame, 1, &code).outcome == -2 && code == 17);
    assert(queries == 2 && inspections == 1 && !open && closes == 1);
    assert(owner.frame(token, borrowed_Frame, 0, &code).outcome == Owner::Stale);
    assert(queries == 2);

    const auto afterNull = owner.start(borrowed_Start, 0);
    assert(afterNull.token && open);
    assert(owner.frame(*afterNull.token, borrowed_Frame, 2, &code).outcome == -2 && code == 17);
    assert(queries == 3 && inspections == 2 && !open && closes == 2);
    assert(owner.frame(*afterNull.token, borrowed_Frame, 0, &code).outcome == Owner::Stale);

    const auto afterFailure = owner.start(borrowed_Start, 0);
    assert(afterFailure.token && open);
    const auto current = *afterFailure.token;
    assert(owner.frame(current, borrowed_Frame, 0, &code).outcome == 0 && code == 43);
    assert(queries == 4 && inspections == 3 && open);

    std::thread foreign([&] {
        code = 17;
        assert(owner.frame(current, borrowed_Frame, 0, &code).outcome == Owner::WrongThread && code == 17);
    });
    foreign.join();
    assert(queries == 4 && inspections == 3);
    assert(owner.frame(current, borrowed_Stop).outcome == 0 && !open && closes == 3);
    code = 17;
    assert(owner.frame(current, borrowed_Frame, 0, &code).outcome == Owner::Stale && code == 17);
    assert(queries == 4 && inspections == 3);

    const auto reopened = owner.start(borrowed_Start, 0);
    assert(reopened.token && open);
    assert(owner.frame(current, borrowed_Frame, 0, &code).outcome == Owner::Stale);
    assert(owner.frame(*reopened.token, borrowed_Frame, 0, &code).outcome == 0 && code == 43);
    assert(queries == 5 && inspections == 4);
    assert(owner.frame(*reopened.token, borrowed_Stop).outcome == 0 && !open && closes == 4);

    const auto statusParent = owner.start(borrowed_Start, 0);
    assert(statusParent.token);
    assert(owner.frame(*statusParent.token, borrowed_Status, 2, &code).outcome == 0);
    assert(code == -71 && requests == 1 && inspections == 4 && open);
    assert(owner.frame(*statusParent.token, borrowed_Status, 0, &code).outcome == 0);
    assert(code == 43 && requests == 2 && inspections == 5);
    assert(owner.frame(*statusParent.token, borrowed_Stop).outcome == 0);

    // Null success, failed output consumption, and count drift must all
    // roll back the publication. Count drift never reaches the provider.
    for (int mode : {1, 3, 4}) {
        const auto active = owner.start(borrowed_Start, 0);
        assert(active.token);
        code = 17;
        assert(owner.frame(*active.token, borrowed_Status, mode, &code).outcome == -2);
        assert(code == 17 && inspections == 5 && !open);
        assert(owner.frame(*active.token, borrowed_Status, 0, &code).outcome == Owner::Stale);
    }
    assert(requests == 4 && closes == 8);

    const auto wide = owner.start(borrowed_Start, 0);
    assert(wide.token);
    code = 17;
    assert(owner.frame(*wide.token, borrowed_Status, 5, &code).outcome == -2);
    assert(code == 17 && requests == 5 && inspections == 5 && !open && closes == 9);
    assert(owner.frame(*wide.token, borrowed_Status, 0, &code).outcome == Owner::Stale);
}
