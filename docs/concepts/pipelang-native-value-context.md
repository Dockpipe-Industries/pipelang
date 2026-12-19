# Native value-context projection

`pipelang.cpp-value-context.v1` is an opt-in synchronous C++ compatibility
projection for a fieldless exported Source model. The native receiver retains
its existing value storage, constructor, copy/move operations and public header.
The compiler emits member definitions; all transition policy stays in Source.
No injected host port, fake callback or persistent thread-bound model is needed.
Omitting this descriptor preserves every existing projection and build default.

The Source operation accepts one named record context and returns
`Result<Commit,Fault>`. A selected record field in `Commit` has the same type as
that context. `Fault` has a selected string message field. Native methods return
bool, preserve that exact failure/cancellation message in their existing string
error member, and clear it on success. An optional scalar output pointer is
zeroed before any conversion/invocation, written only after successful publication,
and may be null. Unexpected native allocation faults are not generic defaults.

The descriptor requires `header`, qualified `class`, `modelHeader`,
`modelNamespace`, `context`, `error` and one through 64 `methods`. `context`
selects the Source parameter and complete field mapping. Scalar fields name
native members. Records recursively map `fields` and optionally a native member;
omitting the member groups separate native fields into one Source record.
A `FixedArray` binding names its native sequence, a logical `count` path and,
for record elements, an `element.fields` mapping. Relative count paths start at
the containing record; `$.` starts at the selected context/argument root.
Counts omitted from native field mappings are derived from sequence sizes.
Multiple sequences sharing one count must agree. Native inputs larger than the
fixed storage retain their real representable logical count while copying only
the bounded prefix, so Source admission can issue its own domain diagnostic.
Returned counts must fit the storage; unrepresentable virtual counts fail closed.

Every Source parameter is bound exactly once. The context is implicit; remaining
arguments specify `source`, native `name` and qualified `type`, optionally
`byReference` and record `fields`. A `CancellationToken` may be supplied directly
or explicitly bound with `role: none`. Each method selects `name`, `source`,
`publication` and `arguments`; optional `output` selects its scalar payload,
native pointer name and type. C++ expressions or snippets are not accepted.

Conversions preserve bool exactly, floating widths without narrowing, and check
integer/enum representation ranges before casts. Records, enums, scalars and
fixed arrays are supported; strings are reserved for the typed diagnostic.
The projection applies a 4,096 scalar/collection-slot bound alongside the existing
1 MiB ownership ceiling. An additional generated static assertion restricts
receiver/model/context/reply and record-element staging storage to 64 KiB.
This does not enlarge internal lowering, evaluation, output or containment guards.
The selected positive `evaluationSteps` defaults to 65,536 and uses the existing
runtime admission; a workload-specific override is explicit metadata, not a new
global default. Qualify its derivation independently.

A local model runs on the invoking thread by default. A method may select
`reusePureModel: true` for a synchronous pure operation on the fieldless model.
The first such call on each thread constructs one const model. Subsequent calls
on that thread reuse its execution resources until thread exit. Each call still
receives its own context, argument checks, transaction and evaluation budget.
No native receiver address or input data is cached. An effectful operation
cannot select this option. A portable native value can be used sequentially
from different threads. The consumer synchronizes concurrent receiver access.

Source runs before publication. All native output conversions finish before
publication, and mapped native members must be nothrow move-assignable.
The default path stages the native context by value. A method may select
`preserveStorage: true` for addressable numeric fields in ordinary value
storage. If every sequence retains its size and at most eight scalar fields
change, the generated method stages their checked representations on the stack.
It checks the caller's optional output before writing any field. This storage
counts against the same 64 KiB frame ceiling. Larger edits and size changes
fall back to the full staged copy. Do not rely on element addresses surviving
that fallback. Proxy elements and bit fields cannot be staged by address.
Only changed top-level members publish, preserving unchanged storage identity;
floating equality for this decision compares exact bits, including signed zero
and NaN payloads. Legacy error storage is distinct from the mapped value context.
The target must have independent value-copy semantics, not own uncopyable external
resources. Callback/lifecycle services retain their separate projection profiles.

The workflow-owned `value-context` fixture independently proves O0/O2 operation,
copy independence, unchanged-vector identity, cancellation, capacity/input-prefix
admission, integer narrowing, malformed replies and nested shared logical counts.
It is a local headless compatibility fixture, not external engine/hardware proof.

The separately selected [calculation-context profile](pipelang-cpp-calculation-context.md)
adds call-local private progress with checked Begin/Step/Finish operations and a
finite turn bound. Stateful calculations cannot select this fieldless profile's
pure model reuse option.
