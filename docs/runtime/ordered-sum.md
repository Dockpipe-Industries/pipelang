# Ordered sums with a 64-bit significand

Import `PipeLang.Numerics` from the exact installed source SDK. Each
`OrderedSum64.Add` consumes one finite binary64 value. Each addition rounds
the exact result to the nearest representable 64-bit significand. Halfway
cases round to even. Reordering terms can change the answer. NaN and
infinity return failure and leave the prior sum intact.

For a nonzero sum, combine the two unsigned 32-bit words as
`Upper() * 2^32 + Lower()`, multiply by `2^(Exponent() - 63)`, and apply
`Negative()`. The leading bit of the upper word is set. Zero is always
positive and all three integer fields are zero. The exponent can exceed the
binary64 range during a sequence. The implementation uses integer operations
on the input bits, including for subnormal values.

The Linux x86-64 hosted test selects `PIPELANG_X11_CASE=numerics` in the
native.x11 workflow. It checks every step against a 64-bit-significand
long double reference with default rounding, including cancellation,
alignment, subnormals, overflow of binary64 range and nonfinite rejection.
This profile covers ordered addition. Multiplication, division, alternate
rounding and other long double formats require separate qualification.
