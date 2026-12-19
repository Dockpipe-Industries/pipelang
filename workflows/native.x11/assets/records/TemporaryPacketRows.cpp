// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Records.h"
#include <pipelang/native/dependency_v1.h>

#include <array>
#include <cassert>
#include <cstring>
#include <cstdint>

extern "C" pipelang_dependency_function_v1 pipelang_dependency_v1_packet_rows;

namespace {
unsigned calls = 0;
unsigned reported = 2048;
bool cancelled = false;
bool terminated = true;
}

extern "C" int queryRows(unsigned* count, Row* rows)
{
    assert(*count == 2048);
    ++calls;
    for (unsigned index = 0; index < *count; ++index) {
        assert(rows[index].revision == 0);
        rows[index].revision = index + 5;
        std::memset(rows[index].label, 'x', sizeof(rows[index].label));
        if (terminated)
            rows[index].label[4] = 0;
    }
    *count = reported;
    return 0;
}

int main()
{
    using Request = pipelang_dependency_request_v1;
    using Reply = pipelang_dependency_reply_v1;
    constexpr auto tableBytes = 2048 * sizeof(Row) + sizeof(unsigned);
    constexpr auto capacity = tableBytes + 4 * sizeof(unsigned);
    alignas(Row) std::array<std::uint8_t, capacity + 5> bytes{};
    Request request{sizeof(Request), sizeof(Reply), 2047, nullptr, 0, bytes.data(), capacity,
        nullptr, [](const void*) -> std::int32_t { return cancelled; }};
    Reply reply{};
    const auto run = [&] {
        bytes.fill(0xff);
        pipelang_dependency_v1_packet_rows(&request, &reply);
        assert(bytes.back() == 0xff);
    };

    run();
    assert(reply.outcome == PIPELANG_DEPENDENCY_SUCCESS_V1 && calls == 1);
    assert(reply.size == 4 * sizeof(unsigned));
    std::array<unsigned, 4> published{};
    std::memcpy(published.data(), request.output, reply.size);
    assert(published[0] == 2047 && published[1] == 2052);

    assert(published[2] == 4 && std::memcmp(request.output + 12, "xxxx", 4) == 0);

    request.output_capacity = tableBytes;
    run();
    assert(reply.outcome == PIPELANG_DEPENDENCY_FAILURE_V1 && !reply.size && calls == 1);
    request.output_capacity = capacity - 1;
    run();
    assert(reply.outcome == PIPELANG_DEPENDENCY_FAILURE_V1 && !reply.size && calls == 2);

    request.output = bytes.data() + 1;
    request.output_capacity = capacity + 2;
    run();
    assert(reply.outcome == PIPELANG_DEPENDENCY_FAILURE_V1 && !reply.size && calls == 3);
    request.output_capacity = capacity + 3;
    run();
    assert(reply.outcome == PIPELANG_DEPENDENCY_SUCCESS_V1 && calls == 4);
    assert(reply.size == sizeof(published) && bytes.front() == 0xff);

    reported = 2049;
    run();
    assert(reply.outcome == PIPELANG_DEPENDENCY_FAILURE_V1 && !reply.size && calls == 5);
    reported = 2047;
    run();
    assert(reply.outcome == PIPELANG_DEPENDENCY_FAILURE_V1 && !reply.size && calls == 6);
    reported = 2048;
    terminated = false;
    run();
    assert(reply.outcome == PIPELANG_DEPENDENCY_FAILURE_V1 && !reply.size && calls == 7);
    cancelled = true;
    run();
    assert(reply.outcome == PIPELANG_DEPENDENCY_CANCELLED_V1 && !reply.size && calls == 7);
}
