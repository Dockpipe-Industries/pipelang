# Ordered products with a 64-bit significand

`PipeLang.Numerics.OrderedProduct64` starts at one. `Multiply` accepts one
finite binary64 term and rounds the exact product to a 64-bit significand,
nearest with ties to even, before accepting the next term. Order matters.
Nonfinite input and an exponent that cannot fit integer storage return failure
without changing the product. Multiplication by zero retains the resulting
sign, including when later terms are negative.

`Upper`, `Lower`, `Exponent` and `Negative` expose the same normalized word
representation as `OrderedSum64`: the unsigned significand is
`Upper * 2^32 + Lower`, scaled by `2^(Exponent - 63)` and signed. Zero has
both words and exponent zero. Unlike the sum, its sign can be negative.
The exponent is an integer rather than a hardware extended-format field.
This type does not emulate hardware exponent underflow, precision controls,
exception flags or alternate rounding modes.

`ToFloat` rounds the retained value to binary64, nearest with ties to even.
It produces subnormals, signed zero and signed infinity at the corresponding
binary64 boundaries. It uses integer bit operations and neither observes nor
changes the caller's floating point rounding controls. Callers requiring
finite-only results must apply their existing finite admission after conversion.

The implementation multiplies bounded 16-bit limbs and retains guard/sticky
bits before rounding; intermediate signed integer arithmetic does not overflow.
Every Source operation remains charged to the caller's ordinary evaluation
budget. It creates no unbounded loops or collections, changes no default
limits, and introduces no suspension or cancellation boundary. Enclosing
operations retain responsibility for their existing cancellation admission
and atomic publication policy.

The existing Linux x64 `numerics` qualification group compares every operation
and binary64 conversion to an independent 64-significand `long double` oracle
under nearest rounding. It covers 1024 randomized products, signed zero,
subnormal and overflow conversion, nonfinite refusal, halfway cases,
cancellation admission and evaluation-budget rollback. One decimal sequence
also proves that the binary64 capacity then binary32 quotient matches the
retained native result where sequential binary64 multiplication differs.
This is Source qualification against an exact installed compiler, not a new
installed SDK receipt or cross-platform extended-format qualification.

## Explicit operation profiles

`MultiplyWithProfile(term, significandBits, rounding)` selects a precision in
2..64 and one `ProductRounding` value: Nearest, Down, Up or TowardZero.
It rounds directly from the exact128-bit limb product to that precision;
it does not round to64 bits and then round again. Invalid precision returns
failure without changing the prior value. The retained words remain normalized
in64-bit storage, with zeros below the selected precision. Each operation can
supply its own profile, including after earlier operations used another profile.

`ToFloatWithRounding(rounding)` independently selects the binary64 conversion
policy, including directed overflow to maximum finite or infinity and directed
underflow to the least subnormal or signedzero. The existing `Multiply` and
`ToFloat` methods retain their fixed64-significand, nearest/ties-even behavior.
Neither explicit method observes or changes machine rounding controls.

The Source API requires a supplied profile. Current `FloatingEnvironment`
metadata reports portable rounding and selected binary32 input/result controls,
but does not report active long-double significand precision. There is no
portable automatic selection of this extended profile and no production
capacity cutover based on an assumed machine state. The integer exponent also
retains the existing storage contract rather than emulating hardware extended
underflow/overflow, and the type does not synthesize floating exception flags.
Those contracts need separate capability and qualification before full native
extended-arithmetic parity can be claimed.

A separate integer/binary64-only fixture keeps the ordinary binary32 admission
contract unchanged. On Linux x64 it compares24/53/64-bit steps against independent
x87 controls in all four rounding modes; it also tests every admitted precision,
invalid-precision rollback and independence from the current host controls.
Controls are changed and restored only inside the bounded test process.
