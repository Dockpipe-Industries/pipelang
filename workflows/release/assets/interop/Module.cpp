// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/checked_module.hpp>
#include <string_view>

using namespace pipelang::native::checked;
extern "C" pipelang_dependency_function_v1 pipelang_dependency_v1_close_count;

namespace {
const void* retainedKey = nullptr;
void* retained = nullptr;
pipelang_dependency_resource_dispose_v1* releaseModule = nullptr;
int pins = 0;
}

// Stand in for one invocation's resource registry and count transfers.
extern "C" std::int32_t pipelang_dependency_pin_v1(const Request*, const void* key, void* handle,
                                                  pipelang_dependency_resource_dispose_v1* dispose)
{
    if (key == retainedKey && retained)
        return 2;
    if (!key || !handle || !dispose || retained)
        return 0;
    retainedKey = key;
    retained = handle;
    releaseModule = dispose;
    ++pins;
    return 1;
}

int main(int argc, char** argv)
{
    if (argc != 2)
        return 1;
    const std::string_view scenario = argv[1];
    Request request{};
    request.request_size = sizeof(Request);
    request.reply_size = sizeof(Reply);
    request.cancelled = [](const void*) -> std::int32_t { return 0; };
    Reply reply{};
    pipelang_dependency_v1_close_count(&request, &reply);
    if (scenario == "absent" || scenario == "incomplete") {
        const auto expected = scenario == "absent" ? missingModule : missingSymbol;
        if (reply.outcome != PIPELANG_DEPENDENCY_FAILURE_V1 || reply.scalar != expected || pins != 0)
            return 2;
        return 0;
    }
    if (scenario != "complete" || reply.outcome != PIPELANG_DEPENDENCY_SUCCESS_V1 ||
        reply.scalar != 23 || pins != 1)
        return 3;
    pipelang_dependency_v1_close_count(&request, &reply);
    releaseModule(retained);
    if (reply.outcome != PIPELANG_DEPENDENCY_SUCCESS_V1 || reply.scalar != 23 || pins != 1)
        return 4;
    return 0;
}
