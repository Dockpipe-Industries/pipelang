// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_v1.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#ifdef PIPELANG_OBSERVE_COMPARISON
#include <openssl/crypto.h>
#else
extern "C" int __real_CRYPTO_memcmp(const void*, const void*, std::size_t);
#endif

extern "C" pipelang_dependency_function_v1 pipelang_dependency_v1_digest_equal_256;

namespace {

unsigned comparisons = 0;

struct CancellationProbe {
    unsigned cancelOnPoll;
    mutable unsigned polls = 0;
};

std::int32_t pollCancellation(const void* context)
{
    const auto& probe = *static_cast<const CancellationProbe*>(context);
    ++probe.polls;
    return probe.polls == probe.cancelOnPoll;
}

void checkComparison(unsigned cancelOnPoll, std::int64_t expectedOutcome,
                     unsigned expectedPolls, unsigned expectedComparisons, bool mismatch = false)
{
    comparisons = 0;
    CancellationProbe probe{cancelOnPoll};
    std::array<std::uint8_t, 64> digests{};
    if (mismatch)
        digests.back() = 1;
    pipelang_dependency_reply_v1 reply{};
    const pipelang_dependency_request_v1 request{
        sizeof(pipelang_dependency_request_v1), sizeof(reply), 0,
        digests.data(), digests.size(), nullptr, 0, &probe, pollCancellation
    };

    pipelang_dependency_v1_digest_equal_256(&request, &reply);

    const auto expectedScalar = expectedOutcome == PIPELANG_DEPENDENCY_SUCCESS_V1 && !mismatch ? 1 : 0;
    if (reply.outcome != expectedOutcome || reply.scalar != expectedScalar || reply.size != 0 ||
        probe.polls != expectedPolls || comparisons != expectedComparisons) {
        std::fprintf(stderr, "Unexpected provider result at cancellation poll %u (%u polls, %u comparisons)\n",
                     cancelOnPoll, probe.polls, comparisons);
        std::exit(EXIT_FAILURE);
    }
}

}

// Observe whether cancellation stopped the comparison while still calling the installed implementation.
#ifdef PIPELANG_OBSERVE_COMPARISON
extern "C" int observe_comparison(const void* left, const void* right, std::size_t size)
{
    ++comparisons;
    return CRYPTO_memcmp(left, right, size);
}
#else
extern "C" int __wrap_CRYPTO_memcmp(const void* left, const void* right, std::size_t size)
{
    ++comparisons;
    return __real_CRYPTO_memcmp(left, right, size);
}
#endif

int main()
{
    checkComparison(1, PIPELANG_DEPENDENCY_CANCELLED_V1, 1, 0);
    checkComparison(2, PIPELANG_DEPENDENCY_CANCELLED_V1, 2, 1);
    checkComparison(0, PIPELANG_DEPENDENCY_SUCCESS_V1, 2, 1, true);
    checkComparison(0, PIPELANG_DEPENDENCY_SUCCESS_V1, 2, 1);
    std::puts("Provider cancellation before and after comparison and successful control passed");
}
