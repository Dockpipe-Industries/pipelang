# Opt-in static ordinary-model functions

`pipelang.cpp-static-model-function.v1` projects a synchronous ordinary Source
operation onto an existing public static C++ function. The typed model runtime supports
call-local object construction and mutation.

The Source owner must be a fieldless nongeneric exported model without a base,
interfaces or authored constructor policy. The operation must be public,
ordinary, synchronous and nongeneric, with at most 16 parameters. Initial ABI
values are bool, int64, uint32, binary64, binary32 and closed records containing
those values. A cancellation token can be a direct input; it cannot escape in
an output or record. Objects, handles, dynamic storage, collections, Result
payloads and callbacks are not projected through this profile. Local Source
objects remain ordinary bounded runtime values and never cross the C++ ABI.

The descriptor names `header`, `class`, `name`, `source`, `modelHeader`,
`modelNamespace`, `records` and `onFailure`. Record mappings select an exact
native type and one distinct native field for every Source field. Native record
fields must match their Source scalar/record types exactly, and native records
must be trivially copyable with standard layout. The generated function-pointer
assertion requires the selected native declaration to be static, with the exact
result, parameter and optional noexcept signature. Overloaded native names are
outside the initial unambiguous declaration profile.

Every call creates its own typed model/domain. There is no model cache,
cross-call state, new scheduling loop or asynchronous polling. Parameters are
copied into owned Source scalar/record inputs, and return values are copied out
before the call-local model is destroyed. Cancellation tokens are forwarded;
the Source operation retains its own cancellation admission and result policy.

Per-call evaluation defaults remain65, 536 steps. An optional positive
`evaluationSteps` can narrow that allowance but cannot increase it. Default
initialization, graph and ownership limits remain unchanged. Closed ABI shapes
are limited to 16 nesting levels, 128 fields per record, 4096 logical value slots
and the existing 64 KiB generated-frame ceiling. Source projection output remains
bounded to 4MiB. Unsupported shapes and overlapping fields fail before output is
published. The native compiler checks the final ABI and frame sizes.

`onFailure` is mandatory. `throw` preserves native construction exceptions and
converts a typed-model transport failure to its existing ExecutionFailure with
the original transport diagnostic. `terminate` terminates on any unexpected
construction, transport or conversion exception. Optional `noexcept: true`
requires the terminate policy. There is no implicit fallback value or diagnostic
substitution. Expected numeric invalid-input behavior belongs in the Source
operation; a plain numeric native signature cannot transport a typed domain
failure or cancellation result implicitly.

The native.x11 workflow's independent `staticmodel` group qualifies call-local
effects, scalar and record results, cancellation forwarding, thread isolation,
Step-budget failure/recovery and explicit termination. It measures warmed
allocations and 256-call timings against the same direct typed-model invocation,
then rejects state, object escape, authored constructors, unsafe policy/budget
selections, field overlap, native ABI/type mismatch and oversized frames. This
is a local compiler/SDK projection witness, not complete engine or hosted proof.
