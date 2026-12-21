# Ordinal UTF-8 comparison

DockPipe MCP #11 orders the union of two descriptor inventories. The full
profile has 129 names with long shared prefixes. Even a natural merge of the
two ordered runs can exhaust the default evaluation segment when each byte
is compared in source. PipeLang's package inventory also needs this ordering.
A search of the owning repository on 2026-12-21 found no dedicated comparison
story. This task covers the missing primitive only.

Expose string.Utf8Compare(left, right) in both generated models and direct
native applications. Validate both inputs under the current string policy,
compare unsigned UTF-8 bytes in ordinal order, preserve embedded zeroes and
return exactly -1, 0 or 1. Reject non-string operands and wrong arity. Avoid
locale handling, normalization and allocation. Keep application sorting and
runtime budgets outside the operation. This comparison is for public names.
Use the cryptographic provider for fixed-width credential digest equality.

Exercise empty strings, prefixes, multibyte text, embedded zeroes, invalid
UTF-8 from host bindings and both order directions. Rebuild the paired SDK
and link runtime before running consumers. Retain all 129 MCP comparisons.
