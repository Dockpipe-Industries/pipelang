// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/checked_operation.hpp>
#include <thread>

using namespace pipelang::native::checked;
extern "C" pipelang_dependency_function_v1 pipelang_dependency_v1_close_count;

namespace {
int calls = 0;

std::int32_t cancelled(const void* context)
{
    return context != nullptr;
}
}

extern "C" int CounterCloses()
{
    ++calls;
    return 23;
}

int main()
{
    Request request{};
    request.request_size = sizeof(Request);
    request.reply_size = sizeof(Reply);
    request.cancelled = cancelled;
    Reply reply{};
    const auto invoke = [&] {
        pipelang_dependency_v1_close_count(&request, &reply);
    };

    // First use must never let a worker claim the application thread.
    std::thread worker(invoke);
    worker.join();
    if (reply.outcome != PIPELANG_DEPENDENCY_FAILURE_V1 || reply.scalar != wrongThread || calls != 0)
        return 1;

    request.cancellation_context = &request;
    invoke();
    if (reply.outcome != PIPELANG_DEPENDENCY_CANCELLED_V1 || calls != 0)
        return 2;

    request.cancellation_context = nullptr;
    request.scalar = 42;
    invoke();
    if (reply.outcome != PIPELANG_DEPENDENCY_FAILURE_V1 || reply.scalar != invalidRequest || calls != 0)
        return 3;

    request.scalar = 0;
    invoke();
    if (reply.outcome != PIPELANG_DEPENDENCY_SUCCESS_V1 || reply.scalar != 23 || calls != 1)
        return 4;
    return 0;
}
