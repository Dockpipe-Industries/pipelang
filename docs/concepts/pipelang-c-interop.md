# Checked synchronous C interop

The installed `pipelang-objectc` supports a standalone, explicitly selected C
interop profile on Linux x64. It compiles a public static synchronous PipeLang
entry into a relocatable object using a host C++20 compiler. The object calls C
symbols using the header-checked ABI. The profile shares the ordinary source
lexer, parser, expression syntax, and statement syntax where admitted.

```sh
"$objectc" --source PointerSample.pipe --entry NativeProof.X11.PointerSample.Run \
    --target linux-x64 --c-interop-cxx /usr/bin/c++ --c-interop-symbol x11_pointer_sample \
    --c-interop-include /absolute/path/to/headers --profile release --output pointer.o
```

The optional include directory can be repeated. The selected native compiler
and headers are build inputs. Supply headers and libraries from the same ABI
version. The entry contains one static method, uses local scalar state, and has
a C `int` outcome. The profile supports scalar locals, conditional and loop
control flow, checked native calls, and the acquisition and borrow constructs
below. Debug and release both perform the same admission checks.

## Imports and layout

The `extern C` block selects the headers and lists the C identifiers visible to
the source. `opaque` admits an opaque pointer type such as `Ptr<Display>`.
`layout` specifies C storage size and alignment and checks each selected
field's exact type and offset. The current LP64 scalars are `cint`, `cuint`,
`culong`, `byte`, `float` (binary64), and `bool` where the header exposes a compatible Boolean. `Ref<T>` is mutable C storage passed by pointer. Use
`addressOf` to designate a declared layout field as an in/out argument. The
profile reserves `ErasedPtr<T>` for a selected field whose C declaration is
`void *` and whose API guarantees a payload of the authored layout `T`.
This typed assertion is the author's responsibility independent of the checked
C field layout.

The compiler checks C function signatures against the selected headers before
publishing an object. Call arguments must have the exact admitted types.
Effectful C calls are separate statements or the sole expression of a scalar
initializer or assignment. C constants are imported with a declared integer
type and checked for representability.

## Acquisition and synchronous views

An `acquire` signature names its release and declares the checked success
condition as a comparison against an integer constant. A `release` signature
owns a cleanup entry. These functions are admitted only as the corresponding
clauses of a resource scope.

```pipe
acquire FreeData cint GetData(Ptr<Display> display, Ref<Cookie> cookie) succeeds != 0;
release void FreeData(Ptr<Display> display, Ref<Cookie> cookie);

// In the entry body, inside the resource's owner thread.
cint firstByte = 0;
cint received = 0;
using (received = GetData(display, addressOf(event.cookie))) {
    borrow (RawEvent data = event.cookie.data) {
        borrow (View<byte> mask = data.mask, data.maskLength, 32) {
            if (mask.Length != 0)
                firstByte = toInt(mask.At(0));
        }
    }
} finally {
    FreeData(display, addressOf(event.cookie));
}
```

A successful acquire installs cleanup before the body can return, hit a bounds
check, or exhaust the execution budget. Failed acquisition skips both body and
cleanup. A nonvoid release status must be captured in an existing scalar
local. Release uses the same owner and mutable storage. Scalar release
arguments are literals or C constants. Nested resources unwind in reverse
order. The scope needs no general-purpose asynchronous resource contract.
[PipeLang #91](https://github.com/Dockpipe-Industries/pipelang/issues/91)

A borrow must come from storage belonging to an active acquisition or through
another live borrow of that storage. The compiler admits reads of declared
fields, `Length`, and bounds-checked `At`. Borrowed records and views are
read-only. They cannot be copied to scalar storage, returned, or used outside
their blocks. C calls and suspension are forbidden inside a borrow. The view
length is checked against its authored cap. The source API supplies the actual
extent, alignment, and lifetime of the pointed-to allocation. A bounded view
still depends on that native API contract.

The exported function takes a leading Linux `pthread_t` captured while the
native owner is alive, followed by the authored parameters. It checks owner
identity, nonnull inputs, and aligned and disjoint mutable records on entry.
The caller supplies the owner of the handles and valid C storage for the call.
The boundary reserves `-1` for a wrong thread, `-2` for invalid storage, borrow
access or arithmetic overflow, and `-3` for the 65,536-step budget. Author
cancellation checks return an outcome from inside the synchronous scopes.
Cleanup uses local synchronous guards and has no additional cancellation
checkpoint before releasing an acquired resource.

## Owner-thread leases

A successful status-returning acquisition can outlive a synchronous call when
it has one opaque owner pointer as its first argument, with scalar arguments
after it. Its release takes the same owner pointer and uses scalar literals
or C constants for scalar arguments. It returns either `void` or `cint`.
Use `LeaseStart<Acquisition>` as
the first parameter of the start entry and `Lease<Acquisition>` as the first
parameter of each bounded frame entry. Pass the installed SDK's include
directory with `--c-interop-include`.

```pipe
using lease (capture, status = AcquirePointer(display, window)) {
    cint cancelled = IsCancelled(display);
    if (cancelled != 0)
        return 3;
} finally {
    ReleasePointer(display);
}
```

Successful acquisition arms the release immediately. Falling through the body
requests publication. The SDK publishes a token only if the start entry then
returns zero. A denied acquisition arms no release. A return from inside the
body, a start failure, or a compiler budget or access failure rolls back an
armed acquisition. The compiler allows one lease acquisition site per start
entry. Frame entries can pass `capture.Owner` to checked C imports. The owner
pointer comes from the acquisition. `endLease(capture)` requests release
after the frame has unwound its lexical resource scopes.

When a release function can independently release several resources for one
owner, its declaration can name the argument that identifies the resource.

```pipe
acquire ReleaseSlot cint AcquireSlot(Ptr<Device> owner, cint slot) succeeds == 0;
release void ReleaseSlot(Ptr<Device> owner, cint slot, bool flush) identifies(slot);
```

The API must guarantee that distinct values identify independent resources
for that owner. Every matching acquire import declares a parameter with the
same name and integer or Boolean type. Before a checked call acquires the
resource, it compares the acquire key with the cleanup key. A keyed lexical
scope may share the lease's release function when it addresses a different
resource. A mismatch or an overlapping live lease returns the invalid
access outcome before the lexical acquisition. Without a declared key, the
lease reserves its release function within the start and frame entries.

The host creates a nonmovable
`pipelang::native::NativeLeaseOwner<Display, &AcquirePointer, &ReleasePointer>` from
`<pipelang/native_lease.hpp>` on the native owner thread. It calls `start`
with the generated start entry and its arguments, then passes the returned
token and a generated frame entry to `frame`. The host keeps one owner per
resource and keeps its native owner and link module alive until cleanup. The
SDK rejects tokens for expired or different acquisitions and rejects calls
from another thread before invoking PipeLang. A live lease also rejects
another start on the same owner. Start and frame arguments after the context
follow the ordinary C interop ABI.

Each frame has its own execution budget. Ordinary frame returns keep the
lease live. An explicit `endLease` or a negative frame outcome releases it
after local cleanup. For abandonment, call `close(token)` on the owner
thread. Owner destruction also releases an active lease and must take place
on that thread before native shutdown. Use `close` when the release result
is needed. A wrong-thread call returns `-1` and a stale token returns `-4`.
Reentrant operations and attempts to start while a lease is live return `-5`.

The SDK reports the original outcome and the optional `cint` release status
separately. Interpret the status according to the release API. A release is
attempted once even if it reports failure. A frame-local cookie still uses
`using` and its views expire within that call. Only copied scalar values
can leave a borrow. Lease contexts cannot be stored in PipeLang locals,
passed to C imports, or used across suspension.

The X11 workflow provides an installed-SDK reference. It exercises the C
calls, caller-owned output, sparse valuators, cancellation, partial failure,
and capture across bounded frames without requiring a running display.
[Native X11 workflow](../../workflows/native.x11/README.md)
