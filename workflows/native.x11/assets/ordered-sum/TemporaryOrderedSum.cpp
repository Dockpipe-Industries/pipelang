// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/hosted_session.hpp>

#include <bit>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>

namespace native = pipelang::native_app_v19;
extern "C" const native::HostedModel proof_ordered_sum;

namespace {
class Oracle {
public:
    void append(double term)
    {
        const auto accepted = session.call("", {std::bit_cast<std::int64_t>(term)}).integer();
        assert(accepted == std::isfinite(term));
        if (accepted)
            expected += static_cast<long double>(term);

        int exponent = 0;
        const auto fraction = std::frexp(std::abs(expected), &exponent);
        const auto bits = static_cast<std::uint64_t>(std::ldexp(fraction, 64));
        const auto upper = static_cast<std::int64_t>(bits >> 32);
        assert(session.call("SignedUpper", {}).integer() == (expected < 0 ? -upper : upper));
        assert(session.call("Lower", {}).integer() == static_cast<std::uint32_t>(bits));
        assert(session.call("Exponent", {}).integer() == (expected == 0 ? 0 : exponent - 1));
    }

private:
    native::HostedSession session{proof_ordered_sum, {}};
    long double expected = 0;
};
}

int main()
{
    static_assert(std::numeric_limits<long double>::digits == 64);
    Oracle cancellation;
    for (double value : {1e18, 1.0, -1e18, -1.0, -0.0, 0x1p-1074, -0x1p-1074,
                         1.0, -0x1p-65, -0x1p-64, 0x1p-65, 0x1p-63, 0x1p-64,
                         std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
        cancellation.append(value);
    for (int distance = 0; distance <= 70; ++distance) {
        const auto value = std::ldexp(1.0, -distance);
        Oracle boundary;
        for (double term : {1.0, -value, -1.0, value, -1.0, value, 1.0, -value})
            boundary.append(term);
    }
    Oracle wide;
    const auto maximum = std::numeric_limits<double>::max();
    for (double value : {maximum, maximum, -maximum, -maximum})
        wide.append(value);

    std::mt19937_64 random(4124);
    for (int trial = 0; trial < 64; ++trial) {
        Oracle sequence;
        const int scale = static_cast<int>(random() % 1800) - 900;
        for (int index = 0; index < 64; ++index) {
            const auto value = std::bit_cast<std::int64_t>(random());
            const int shift = static_cast<int>(random() % 80);
            sequence.append(std::ldexp(static_cast<double>(value), scale - shift));
        }
    }
    std::cout << "OrderedSum64 passed 4096 randomized additions and directed boundaries.\n";
}
