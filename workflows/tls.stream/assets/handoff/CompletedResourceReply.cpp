// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_resource_v1.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>

namespace {

char witnessType;

}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_witness_publish_reader)
{
    auto bytes = std::make_unique<std::uint8_t[]>(3);
    bytes[0] = 0;
    bytes[1] = 255;
    bytes[2] = 128;
    std::int64_t ticket = 0;
    if (!pipelang_dependency_publish_v1(request, &witnessType, bytes.get(),
            [](void* value) { delete[] static_cast<std::uint8_t*>(value); }, &ticket)) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
        return;
    }
    bytes.release();
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, ticket, 0};
}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_witness_completed_read)
{
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    const auto* bytes = static_cast<std::uint8_t*>(pipelang_dependency_borrow_v1(request, &witnessType));
    if (!bytes || request->output_capacity != 3) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
        return;
    }
    const auto deadline = Clock::now() + 4s;
    while (!request->cancelled(request->cancellation_context) && Clock::now() < deadline) {
        std::this_thread::sleep_for(5ms);
    }
    if (!request->cancelled(request->cancellation_context)) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 2, 0};
        return;
    }
    for (std::size_t index = 0; index < 3; ++index)
        request->output[index] = bytes[index];
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 3, 3};
}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_witness_wait_until)
{
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::time_point(std::chrono::milliseconds(request->scalar));
    if (deadline > Clock::now() + 4s) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
        return;
    }
    while (Clock::now() < deadline) {
        if (request->cancelled(request->cancellation_context)) {
            *reply = {PIPELANG_DEPENDENCY_CANCELLED_V1, 2, 0};
            return;
        }
        std::this_thread::sleep_for(5ms);
    }
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
}
