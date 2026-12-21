// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_v1.h>

#include <cstdint>
#include <cstdio>
#include <string_view>

extern "C" pipelang_dependency_function_v1 pipelang_dependency_v1_resolve_ipv4;

namespace {

std::int32_t isCancelled(const void* context)
{
    return *static_cast<const bool*>(context);
}

pipelang_dependency_reply_v1 resolve(std::string_view host, bool cancelled)
{
    pipelang_dependency_reply_v1 reply{};
    const pipelang_dependency_request_v1 request{
        sizeof(pipelang_dependency_request_v1), sizeof(reply), 5000,
        reinterpret_cast<const std::uint8_t*>(host.data()), host.size(),
        nullptr, 0, &cancelled, isCancelled
    };
    pipelang_dependency_v1_resolve_ipv4(&request, &reply);
    return reply;
}

}

int main()
{
    const auto cancelled = resolve("localhost", true);
    if (cancelled.outcome != PIPELANG_DEPENDENCY_CANCELLED_V1) {
        std::fputs("IPv4 resolution ignored cancellation\n", stderr);
        return 1;
    }

    const auto reply = resolve("localhost", false);
    if (reply.outcome != PIPELANG_DEPENDENCY_SUCCESS_V1 || reply.scalar != 0x7f000001) {
        std::fputs("The platform provider failed to resolve localhost to 127.0.0.1\n", stderr);
        return 1;
    }
}
