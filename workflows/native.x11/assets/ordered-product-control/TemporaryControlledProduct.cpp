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
#include <fpu_control.h>

namespace native = pipelang::native_app_v19;
extern "C" const native::HostedModel proof_ordered_product;

namespace {
class Oracle {
public:
    Oracle(int precision = 64, int rounding = 0, bool controlled = false)
        : precision_(precision), rounding_(rounding), controlled_(controlled)
    {
    }

    void multiply(double term)
    {
        pipelang::model::CancellationSource cancellation;
        const auto accepted = controlled_
            ? session.call("Profile", {std::bit_cast<std::int64_t>(term), std::int64_t(precision_),
                std::int64_t(rounding_), cancellation.token()}).integer()
            : session.call("", {std::bit_cast<std::int64_t>(term), cancellation.token()}).integer();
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
        const auto actualBits = controlled_
            ? session.call("ProfileBits", {std::int64_t(rounding_)}).integer()
            : session.call("Bits", {}).integer();
        assert(actualBits == std::bit_cast<std::int64_t>(double(rounded)));
    }

    void invalidPrecision() {
        pipelang::model::CancellationSource cancellation;
        for (const std::int64_t precision : {1, 65}) {
            assert(session.call("Profile", {std::bit_cast<std::int64_t>(1.5), precision,
                std::int64_t(rounding_), cancellation.token()}).integer() == 0);
            verify();
        }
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
    int precision_;
    int rounding_;
    bool controlled_;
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
    fpu_control_t originalControl;
    _FPU_GETCW(originalControl);
    for (int precision : {24, 53, 64}) {
        for (int rounding = 0; rounding < 4; ++rounding) {
            const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
            assert(std::fesetround(modes[rounding]) == 0);
            fpu_control_t control;
            _FPU_GETCW(control);
            control = control & ~_FPU_EXTENDED;
            if (precision == 24)
                control = control | _FPU_SINGLE;
            else if (precision == 53)
                control = control | _FPU_DOUBLE;
            else
                control = control | _FPU_EXTENDED;
            _FPU_SETCW(control);
            Oracle directed(precision, rounding, true);
            for (double value : {0.37540863453913936, 0.071999999999999995, 1000.0, -1.0,
                                 0x1p-1074, 0.5, 1.5, 0.5, -1.0, -0.0})
                directed.multiply(value);
            directed.invalidPrecision();
            Oracle wide(precision, rounding, true);
            for (double value : {std::numeric_limits<double>::max(), 1.5, -1.0, 2.0})
                wide.multiply(value);
            for (int trial = 0; trial < 8; ++trial) {
                Oracle varied(precision, rounding, true);
                for (int index = 0; index < 16; ++index) {
                    const auto mantissa = 0x3ff0000000000000ULL | (random() & 0xfffffffffffffULL);
                    double value = std::bit_cast<double>(mantissa);
                    if (random() % 2)
                        value = -value;
                    varied.multiply(value);
                }
            }
            // An explicit profile is independent of the active host profile.
            native::HostedSession supplied{proof_ordered_product, {}};
            pipelang::model::CancellationSource suppliedCancellation;
            for (double value : {0.37540863453913936, 0.071999999999999995, 1000.0}) {
                assert(supplied.call("Profile", {std::bit_cast<std::int64_t>(value), std::int64_t(64),
                    std::int64_t(0), suppliedCancellation.token()}).integer() == 1);
            }
            assert(supplied.call("ProfileBits", {std::int64_t(0)}).integer() == 4628301323521928502LL);
            fpu_control_t after;
            _FPU_GETCW(after);
            assert(after == control);
        }
    }
    _FPU_SETCW(originalControl);
    assert(std::fesetround(FE_TONEAREST) == 0);
    for (int precision = 2; precision <= 52; ++precision) {
        for (int rounding = 0; rounding < 4; ++rounding) {
            for (bool negative : {false, true}) {
                native::HostedSession supplied{proof_ordered_product, {}};
                pipelang::model::CancellationSource token;
                const double halfway = 1.0 + std::ldexp(1.0, -precision);
                const double term = negative ? -halfway : halfway;
                assert(supplied.call("Profile", {std::bit_cast<std::int64_t>(term), std::int64_t(precision),
                    std::int64_t(rounding), token.token()}).integer() == 1);
                const bool outward = (negative && rounding == 1) || (!negative && rounding == 2);
                double expected = outward ? 1.0 + std::ldexp(1.0, 1 - precision) : 1.0;
                if (negative)
                    expected = -expected;
                assert(supplied.call("ProfileBits", {std::int64_t(0)}).integer()
                    == std::bit_cast<std::int64_t>(expected));
            }
        }
    }
    // These two exactly represented factors have a known exact64-bit product.
    constexpr std::uint64_t exact = 0x8000000180000001ULL;
    for (int precision = 53; precision <= 64; ++precision) {
        const int discarded = 64 - precision;
        const auto mask = discarded == 0 ? std::uint64_t(0) : (std::uint64_t(1) << discarded) - 1;
        for (int rounding = 0; rounding < 4; ++rounding) {
            for (bool negative : {false, true}) {
                native::HostedSession supplied{proof_ordered_product, {}};
                pipelang::model::CancellationSource token;
                const double first = negative ? -(1.0 + 0x1p-32) : 1.0 + 0x1p-32;
                for (double term : {first, 1.0 + 0x1p-31}) {
                    assert(supplied.call("Profile", {std::bit_cast<std::int64_t>(term), std::int64_t(precision),
                        std::int64_t(rounding), token.token()}).integer() == 1);
                }
                std::uint64_t expected = exact & ~mask;
                const auto remainder = exact & mask;
                bool increment = false;
                if (discarded != 0 && rounding == 0) {
                    const auto halfway = std::uint64_t(1) << (discarded - 1);
                    increment = remainder > halfway || (remainder == halfway && (expected >> discarded) % 2 != 0);
                } else {
                    increment = remainder != 0 && ((negative && rounding == 1) || (!negative && rounding == 2));
                }
                if (increment)
                    expected += std::uint64_t(1) << discarded;
                assert(supplied.call("Upper", {}).integer() == std::int64_t(expected >> 32));
                assert(supplied.call("Lower", {}).integer() == std::uint32_t(expected));
                assert(supplied.call("Negative", {}).integer() == negative);
            }
        }
    }
    assert(std::fesetround(originalRounding) == 0);
    std::cout << "OrderedProduct64 passed 1024 randomized products, directed boundaries, cancellation, budget rollback and 12 explicit precision/rounding profiles.\n";
}
