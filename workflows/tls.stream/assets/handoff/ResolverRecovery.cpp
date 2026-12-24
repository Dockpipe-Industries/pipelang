// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Exercise the production admission and waiting loop with a deterministic
// resolver. The native entry point is used again after all workers drain.
#include "../../../../modules/platform/native-binding/Platform.cpp"

#include <stdexcept>

namespace {
std::atomic<bool> releaseWorkers{false};
std::atomic<unsigned> started{0};

void delayedLookup(const std::shared_ptr<Lookup>& lookup) noexcept
{
    ++started;
    releaseWorkers.wait(false);
    lookup->address = 0;
    --activeLookups;
}

void check(bool condition, const char* reason)
{
    if (!condition)
        throw std::runtime_error(reason);
}

template<class Predicate>
void waitUntil(Predicate ready)
{
    const auto limit = std::chrono::steady_clock::now() + 5s;
    while (!ready()) {
        check(std::chrono::steady_clock::now() < limit, "resolver worker stalled");
        std::this_thread::sleep_for(2ms);
    }
}

struct Cancellation {
    bool enabled;
    mutable unsigned polls = 0;
};

std::int32_t pollCancellation(const void* context)
{
    const auto& cancellation = *static_cast<const Cancellation*>(context);
    return cancellation.enabled && ++cancellation.polls > 1;
}

Reply lookup(bool cancel, bool native = false)
{
    const std::string_view host = native ? "localhost" : "absent.invalid";
    const Cancellation cancellation{cancel};
    Reply reply{};
    const Request request{
        sizeof(Request), sizeof(Reply), native || cancel ? 5000 : 40,
        reinterpret_cast<const std::uint8_t*>(host.data()), host.size(),
        nullptr, 0, &cancellation, pollCancellation
    };
    const auto start = std::chrono::steady_clock::now();
    if (native)
        pipelang_dependency_v1_resolve_ipv4(&request, &reply);
    else
        resolveWithDeadline<delayedLookup>(&request, &reply);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    if (!native)
        check(elapsed < 1s, "stalled resolver held the caller");
    if (!native && !cancel && !releaseWorkers.load() && activeLookups == 1)
        check(elapsed >= 40ms, "lookup returned before deadline");
    return reply;
}
}

int main()
{
    try {
        check(lookup(false).outcome == PIPELANG_DEPENDENCY_FAILURE_V1, "missing timeout");
        for (unsigned index = 1; index < 16; ++index)
            check(lookup(true).outcome == PIPELANG_DEPENDENCY_CANCELLED_V1, "missing cancellation");
        waitUntil([] { return started == 16; });
        check(activeLookups == 16, "outstanding worker lost its slot");
        check(lookup(false).outcome == PIPELANG_DEPENDENCY_FAILURE_V1, "saturation accepted work");
        check(started == 16 && activeLookups == 16, "resolver exceeded worker bound");
        releaseWorkers = true;
        releaseWorkers.notify_all();
        waitUntil([] { return activeLookups == 0; });
        check(lookup(false).outcome == PIPELANG_DEPENDENCY_FAILURE_V1, "unknown host succeeded");
        waitUntil([] { return activeLookups == 0; });
        check(started == 17, "recovered lookup did not execute");
        const auto local = lookup(false, true);
        check(local.outcome == PIPELANG_DEPENDENCY_SUCCESS_V1 && local.scalar == 0x7f000001,
            "localhost resolution failed after saturation");
        waitUntil([] { return activeLookups == 0; });
        return 0;
    } catch (const std::exception& error) {
        releaseWorkers = true;
        releaseWorkers.notify_all();
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
