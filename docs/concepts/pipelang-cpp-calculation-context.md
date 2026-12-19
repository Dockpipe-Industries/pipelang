# Checked native calculation contexts

The explicitly selected `pipelang.cpp-calculation-context.v1` owner projection
extends the checked value-context mapping with private resumable calculation.
It does not change the ordinary model invocation, execution-segment allowance,
collection limits, initialization limits or 64 KiB native projection frame guard.
Local qualification belongs to `workflows/native.x11`'s `valuecontext` group;
other platforms and direct native lowering need separate proof.

The descriptor retains `header`, `class`, `modelHeader`, `modelNamespace`,
`context`, `error` and optional `evaluationSteps` from the value-context profile.
Each method replaces `source` with `begin`, `step`, `finish` and a positive
`maximumTurns` size_t integer. It retains the checked `arguments`, `publication`,
optional `output` and optional `preserveStorage` mappings. Arbitrary C++ text
is not accepted. `reusePureModel` is refused. Ordinary fieldless pure exports
can continue using separate value-context descriptors and generated files.

The exported model has no base or interfaces and admits only an empty authored
constructor. Checked ordinary field initializers may construct private progress
under the unchanged model initialization limits. The three distinct,
visible, synchronous, nongeneric instance operations must have these shapes:

```text
Begin(Context before, Arguments..., CancellationToken token) -> Result<void,Fault>
Step(CancellationToken token) -> Result<bool,Fault>
pure Finish(CancellationToken token) -> Result<Commit,Fault>
```

Begin and Step are mutable. Begin has exactly one cancellation token; Step and
Finish each accept only that token. Fault types agree, and the selected commit
publication has exactly the input context type. Record, scalar and bounded-array
mapping checks remain the value-context checks. Externally supplied services
and object references cannot be mapped as calculation inputs.

One native call constructs one model on its caller thread, invokes Begin once,
and invokes Step until true or the declared turn bound. The final complete Step
counts toward the bound. Exhaustion refuses before another invocation. Every
transport and domain result is inspected before advancing. Each invocation has
the selected existing execution-segment allowance; helpers share their owning
invocation's allowance. A descriptor must derive its finite turn bound from
the owning domain limits; it does not increase any runtime budget.

Finish runs only after a successful complete Step. The Source Finish operation
owns its cancellation check. A successful Finish can linearize before subsequent
cancellation. Every fallible native conversion, including optional output, is
staged before publication. Failures, cancellation, malformed values, transport
exhaustion and turn exhaustion preserve the receiver's checkpoint and zero an
optional output. The legacy error string receives the existing transport or
typed Fault message projection. Source operations retain their typed fault code
and cancellation outcomes. Expected execution exceptions retain the existing
value-context compatibility handling.

Private progress is destroyed at the end of each call. No model pointer is
retained in the native class, and its layout and ABI do not change. Whole native
calls may move sequentially between threads. This profile does not introduce
concurrent receiver access, callbacks, waits, delays or native engine logic.
