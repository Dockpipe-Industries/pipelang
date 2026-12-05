// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_v1.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <thread>
#include <unistd.h>

namespace binding_fixture {

void copyPayload(const uint8_t* source, uint64_t length, uint8_t* destination) noexcept;

}

namespace {

std::atomic<bool> cleaned{false};

class ActiveOperation {
public:
    ActiveOperation()
    {
        cleaned.store(false);
    }

    ~ActiveOperation()
    {
        cleaned.store(true);
    }
};

}

PIPELANG_DEFINE_DEPENDENCY_V1(fixture)
{
    using namespace std::chrono_literals;

    if (request->request_size != sizeof(*request) || request->reply_size != sizeof(*reply))
        return;

    switch (request->scalar) {
    case -1:
        reply->outcome = PIPELANG_DEPENDENCY_FAILURE_V1;
        reply->scalar = 73;
        return;
    case -2:
        reply->size = request->output_capacity + 1;
        break;
    case -3:
    case -8: {
        const ActiveOperation operation;
        constexpr int readyFd = 9;
        const char entered = 'e';
        ssize_t written;
        do {
            written = ::write(readyFd, &entered, sizeof(entered));
        } while (written < 0 && errno == EINTR);
        if (written != 1) {
            reply->outcome = PIPELANG_DEPENDENCY_FAILURE_V1;
            reply->scalar = 77;
            return;
        }

        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (std::chrono::steady_clock::now() < deadline) {
            if (request->cancelled(request->cancellation_context)) {
                reply->outcome = request->scalar == -3 ? PIPELANG_DEPENDENCY_CANCELLED_V1
                                                       : PIPELANG_DEPENDENCY_SUCCESS_V1;
                reply->scalar = 74;
                return;
            }
            std::this_thread::sleep_for(1ms);
        }

        reply->outcome = PIPELANG_DEPENDENCY_FAILURE_V1;
        reply->scalar = 75;
        return;
    }
    case -6: {
        std::thread worker([&] { request->cancelled(request->cancellation_context); });
        // Join before returning from the invocation which owns the context.
        worker.join();
        break;
    }
    case -7:
        reply->outcome = 99;
        return;
    case -5:
        reply->scalar = cleaned.load() ? 1 : 0;
        break;
    default:
        if (request->size > request->output_capacity) {
            reply->outcome = PIPELANG_DEPENDENCY_FAILURE_V1;
            reply->scalar = 76;
            return;
        }
        reply->scalar = request->scalar;
        binding_fixture::copyPayload(request->bytes, request->size, request->output);
        reply->size = request->size;
        break;
    }

    reply->outcome = PIPELANG_DEPENDENCY_SUCCESS_V1;
}

PIPELANG_DEFINE_DEPENDENCY_V1(fixture_async)
{
    if (request->size > request->output_capacity)
        return;
    binding_fixture::copyPayload(request->bytes, request->size, request->output);
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, request->scalar, request->size};
}
