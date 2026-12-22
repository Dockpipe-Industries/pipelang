# Exact JSON value input

MCP #11 must forward an opaque arguments object without rewriting whitespace,
escaped keys or number spellings. The compiled consumer exhausted its source
evaluation budget scanning a 4 KiB string. The SDK retains original input
but only exposes the whole document and decoded scalar slices. A search for
JSON reader slices found no dedicated issue on 2026-12-21.

Add a cancellable UTF-8 value observation to the reader, restricted to
completed documents within the single-fragment byte ceiling. Preserve
existing limits, node lifetime checks and object member order. Return the
original value without its member name or surrounding whitespace. Reject
wide encodings instead of returning transcoded data. No per-node storage
increase or unbounded allocations. Cover nested containers, escaped names,
strings, numbers, cancellation, closed documents and the native adapters.
