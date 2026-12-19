// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporarySignedHandle.h"
#include <pipelang/checked_operation.hpp>
#include <pipelang/native_lease.hpp>
#include <array>
#include <cassert>
#include <climits>
#include <cstring>
#include <iostream>
#include <thread>
#include <vector>

using Owner = pipelang::native::NativeLeaseOwner<void, &AcquireMutable, &ReleaseSigned>;
namespace checked = pipelang::native::checked;
extern "C" int checked_signed_scope(pthread_t, int) noexcept;
extern "C" int checked_mutable_start(pthread_t, Owner::StartContext *, checked::ByteView) noexcept;
extern "C" int checked_signed_frame(pthread_t, Owner::FrameContext *, int) noexcept;
namespace {
bool active = false;
int descriptor = -1;
int acquisitions = 0;
int observations = 0;
char *lexicalName = nullptr;
std::vector<int> released;

checked::ByteView text(const char *value)
{
    return {value, static_cast<unsigned int>(std::strlen(value) + 1)};
}

std::int32_t cancelled(const void *)
{
    return 1;
}
}

extern "C" int AcquireSigned(char *name, int mode)
{
    assert(!active && !lexicalName);
    assert(name && name[0] == 0 && name[15] == 0);
    ++acquisitions;
    std::memcpy(name, "done", 5);
    if (mode == 1)
        return SignedHandleFailure;
    descriptor = 0;
    if (mode == 2)
        descriptor = INT_MAX;
    else if (mode == 3)
        descriptor = 37;
    lexicalName = name;
    active = true;
    return descriptor;
}

extern "C" int AcquireMutable(char *name)
{
    assert(!active && !lexicalName && name);
    ++acquisitions;
    assert(std::strcmp(name, "zero") == 0 || std::strcmp(name, "large") == 0 ||
        std::strcmp(name, "fail") == 0 || std::strcmp(name, "early") == 0);
    if (std::strcmp(name, "fail") == 0)
        return SignedHandleFailure;
    descriptor = std::strcmp(name, "large") == 0 ? INT_MAX : 0;
    active = true;
    const bool early = std::strcmp(name, "early") == 0;
    std::memcpy(name, early ? "exit" : "done", 5);
    return descriptor;
}

extern "C" int ReleaseSigned(int value)
{
    assert(active && value == descriptor);
    if (lexicalName)
        assert(std::strcmp(lexicalName, "done") == 0);
    lexicalName = nullptr;
    released.push_back(value);
    active = false;
    return value == INT_MAX ? 13 : 0;
}

extern "C" int InspectSigned(int value)
{
    assert(active && value == descriptor);
    ++observations;
    return value == INT_MAX ? 92 : 91;
}

extern "C" int ModifyName(char *, int)
{
    assert(false && "Protected construction storage reached a mutable provider");
    return 0;
}

int main()
{
    const auto thread = pthread_self();
    assert(checked_signed_scope(thread, 0) == 91 && released == std::vector<int>{0});
    const auto beforeFailure = released.size();
    assert(checked_signed_scope(thread, 1) == 7 && released.size() == beforeFailure && !active);
    assert(checked_signed_scope(thread, 2) == 13 && released.back() == INT_MAX);
    assert(checked_signed_scope(thread, 3) == 17 && released.back() == 37);
    assert(checked_signed_scope(thread, 4) == -3 && released.back() == 0 && !active);
    checked::Request request{};
    request.request_size = sizeof(request);
    request.reply_size = sizeof(checked::Reply);
    request.cancelled = cancelled;
    checked::Reply reply{PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
    {
        checked::OperationScope operation(&request, &reply);
        assert(checked_signed_scope(thread, 5) == 19 && released.back() == 0 && !active);
    }
    const auto beforeForeign = acquisitions;
    int foreign = 0;
    std::jthread worker([&] { foreign = checked_signed_scope(thread, 0); });
    worker.join();
    assert(foreign == -1 && acquisitions == beforeForeign);

    Owner owner;
    const auto opened = owner.start(checked_mutable_start, text("zero"));
    assert(opened.result.outcome == 0 && opened.token && owner.active(*opened.token));
    assert(owner.identifier(*opened.token) == 0);
    const auto beforeForeignLease = observations;
    const auto beforeForeignRelease = released.size();
    int foreignFrame = 0;
    int foreignClose = 0;
    std::jthread foreignOwner([&] {
        foreignFrame = owner.frame(*opened.token, checked_signed_frame, 1).outcome;
        foreignClose = owner.close(*opened.token).outcome;
    });
    foreignOwner.join();
    assert(foreignFrame == Owner::WrongThread && foreignClose == Owner::WrongThread);
    assert(observations == beforeForeignLease && released.size() == beforeForeignRelease && active);
    assert(owner.frame(*opened.token, checked_signed_frame, 1).outcome == 91);
    const auto closed = owner.frame(*opened.token, checked_signed_frame, 0);
    assert(closed.outcome == 0 && closed.cleanupStatus == 0 && !active);
    assert(owner.frame(*opened.token, checked_signed_frame, 1).outcome == Owner::Stale);
    const auto wide = owner.start(checked_mutable_start, text("large"));
    assert(wide.token && owner.identifier(*wide.token) == INT_MAX);
    const auto wideClose = owner.close(*wide.token);
    assert(wideClose.cleanupStatus == 13 && !active);
    const auto failed = owner.start(checked_mutable_start, text("fail"));
    assert(!failed.token && failed.result.outcome == 7 && !active);
    const auto rollbackCount = released.size();
    const auto rollback = owner.start(checked_mutable_start, text("early"));
    assert(!rollback.token && rollback.result.outcome == 8 && released.size() == rollbackCount + 1 && !active);
    const auto beforeMalformed = acquisitions;
    assert(owner.start(checked_mutable_start, checked::ByteView{nullptr, 0}).result.outcome == -2);
    std::array<unsigned char, 17> oversized{};
    assert(owner.start(checked_mutable_start, checked::ByteView{oversized.data(), 17}).result.outcome == -2);
    const std::array<unsigned char, 4> unterminated{'z', 'e', 'r', 'o'};
    assert(owner.start(checked_mutable_start, checked::ByteView{unterminated.data(), 4}).result.outcome == -2);
    const std::array<unsigned char, 5> embedded{'z', 0, 'r', 'o', 0};
    assert(owner.start(checked_mutable_start, checked::ByteView{embedded.data(), 5}).result.outcome == -2);
    assert(acquisitions == beforeMalformed && !active);
    const auto abandonedCount = released.size();
    {
        Owner abandoned;
        assert(abandoned.start(checked_mutable_start, text("zero")).token);
    }
    assert(released.size() == abandonedCount + 1 && released.back() == 0 && !active);
    assert(observations == 3);
    std::cout << "Signed handles preserve zero, exact cleanup, rollback and bounded mutable construction.\n";
}
