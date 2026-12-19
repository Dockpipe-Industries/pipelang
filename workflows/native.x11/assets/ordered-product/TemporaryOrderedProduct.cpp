// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/hosted_session.hpp>

#include <bit>
#include <cassert>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>

namespace native = pipelang::native_app_v19;
extern "C" const native::HostedModel proof_ordered_product;

namespace {
class Oracle {
public:
    void multiply(double term)
    {
        pipelang::model::CancellationSource cancellation;
        const auto accepted = session.call("", {std::bit_cast<std::int64_t>(term), cancellation.token()}).integer();
        assert(accepted == std::isfinite(term));
        if (accepted) {
            // Store after every operation to fix the oracle's sequential rounding.
            volatile long double rounded = expected * static_cast<long double>(term);
            expected = rounded;
        }
        verify();
    }

    void verify()
    {
        int exponent = 0;
        const auto fraction = std::frexp(std::abs(expected), &exponent);
        const auto significand = static_cast<std::uint64_t>(std::ldexp(fraction, 64));
        assert(session.call("Negative", {}).integer() == std::signbit(expected));
        assert(session.call("Upper", {}).integer() == static_cast<std::int64_t>(significand >> 32));
        assert(session.call("Lower", {}).integer() == static_cast<std::uint32_t>(significand));
        assert(session.call("Exponent", {}).integer() == (expected == 0 ? 0 : exponent - 1));
        volatile double rounded = static_cast<double>(expected);
        assert(session.call("Bits", {}).integer() == std::bit_cast<std::int64_t>(double(rounded)));
    }

    void quotient32(double numerator, std::uint32_t expectedBits)
    {
        assert(session.call("Quotient32", {std::bit_cast<std::int64_t>(numerator)}).integer() == expectedBits);
    }

    void cancel()
    {
        pipelang::model::CancellationSource cancellation;
        cancellation.cancel();
        assert(session.call("", {std::bit_cast<std::int64_t>(2.0), cancellation.token()}).integer() == -1);
        verify();
    }

private:
    native::HostedSession session{proof_ordered_product, {}};
    long double expected = 1;
};
}

int main()
{
    static_assert(std::numeric_limits<long double>::digits == 64);
    const int originalRounding = std::fegetround();
    assert(std::fesetround(FE_TONEAREST) == 0);
    Oracle capacity;
    for (double value : {0.37540863453913936, 0.071999999999999995, 1000.0})
        capacity.multiply(value);
    capacity.quotient32(16.99433957483625, 1059124420u);
    capacity.cancel();

    for (double first : {0.0, -0.0, 1.0, -1.0, 0x1p-1074, -0x1p-1074,
                         std::numeric_limits<double>::min(), std::numeric_limits<double>::max()}) {
        Oracle boundary;
        for (double value : {first, -1.0, 0.5, 1.5, 2.0,
                             std::numeric_limits<double>::infinity(),
                             std::numeric_limits<double>::quiet_NaN()})
            boundary.multiply(value);
    }
    for (int distance = 0; distance <= 64; ++distance) {
        Oracle halfway;
        halfway.multiply(1.0 + std::ldexp(1.0, -52));
        halfway.multiply(1.0 + std::ldexp(1.0, -distance));
        halfway.multiply(1.0 - std::ldexp(1.0, -52));
    }
    std::mt19937_64 random(9617);
    for (int trial = 0; trial < 32; ++trial) {
        Oracle sequence;
        for (int index = 0; index < 32; ++index) {
            // Balanced exponents stay inside the independent 80-bit oracle range.
            const auto mantissa = 0x3ff0000000000000ULL | (random() & 0xfffffffffffffULL);
            double value = std::ldexp(std::bit_cast<double>(mantissa), int(random() % 101) - 50);
            if (random() % 2)
                value = -value;
            sequence.multiply(value);
        }
    }
    native::HostedSession bounded{proof_ordered_product, {}, {}, 64};
    pipelang::model::CancellationSource cancellation;
    bool refused = false;
    try {
        bounded.call("", {std::bit_cast<std::int64_t>(1.5), cancellation.token()});
    } catch (const pipelang::model::ExecutionFailure &) {
        refused = true;
    }
    assert(refused);
    assert(bounded.call("Upper", {}).integer() == 2147483648LL);
    assert(bounded.call("Lower", {}).integer() == 0);
    assert(bounded.call("Exponent", {}).integer() == 0);
    assert(std::fegetround() == FE_TONEAREST);
    assert(std::fesetround(originalRounding) == 0);
    std::cout << "OrderedProduct64 passed 1024 randomized products, directed boundaries, cancellation and budget rollback.\n";
}
