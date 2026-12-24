# Checked synchronous C interop

The installed `pipelang-objectc` supports a standalone, explicitly selected C
interop profile on matching Linux, Windows and macOS x64 and ARM64 hosts. It compiles a public static synchronous PipeLang
entry into a relocatable object using a host C++20 compiler. The object calls C
symbols using the header-checked ABI. The profile shares the ordinary source
lexer, parser, expression syntax, and statement syntax where admitted.

```sh
"$objectc" --source PointerSample.pipe --entry NativeProof.X11.PointerSample.Run \
    --target linux-x64 --c-interop-cxx /usr/bin/c++ --c-interop-symbol x11_pointer_sample \
    --c-interop-include /absolute/path/to/headers --profile release --output pointer.o
```

Select `--target host` for the running compiler's target. Use `.obj` for
Windows and `.o` elsewhere. The compiler verifies the machine and
relocatable object format before publication. Select a matching C++20
toolchain with pthread support (LLVM-MinGW on Windows). Borrowed identifiers
and checked operations select the native host ABI. Windows uses four-byte
C long fields and links checked operations into the executable at startup.
Supply a versioned library name such as `libCounter.so.1` on Linux,
`libCounter.1.dylib` beside the loading image on macOS or `libCounter-1.dll`
in the application or system directory on Windows. The package
workflow compiles and links the same C caller in
debug and release and checks layout, signature and borrow failures.
Only a successful native run qualifies a specific host.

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
field's exact type and offset. C long and unsigned long use the host ABI (32 bits on Windows,
64 bits on Linux and macOS). Fixed arrays of 64-bit C long words require
LP64. The scalar types are `cchar` (plain C char), `cshort` (signed 16-bit), `cint`, `cuint`,
`clong`, `culong`, `byte`, `float` (binary64), `float32` (binary32), and `bool` where the header exposes a compatible Boolean. `Ref<T>` is mutable C storage passed by pointer. Use
`addressOf` to designate a declared record or initialized scalar local as
an in/out argument. A scalar reference may be passed to a synchronous import
or a returned-record or allocated-output acquisition. It cannot designate an entry parameter,
constant or computed expression. Two mutable arguments must refer to distinct
storage. The C callee must not retain the address after the call.
The profile reserves `ErasedPtr<T>` for a selected field whose C declaration is
`void *` and whose API guarantees a payload of the authored layout `T`.
This typed assertion is the author's responsibility independent of the checked
C field layout.

The compiler checks C function signatures against the selected headers before
publishing an object. Call arguments must have the exact admitted types.
Effectful C calls are separate statements or the sole expression of a scalar
initializer or assignment. C constants are imported with a declared integer
type and checked for representability. Use `toInt` to widen a `byte` or
`cshort` to `cint`, preserving the sign of a short.

Declare a named C enumeration with `enum ProofChannel;` inside `extern C`.
An import may accept or return that exact type. Declare a member with
`constant ProofChannel ProofLeft;`. Header checks verify that the type
is an enum and the constant has that type. Use equality and inequality
with the same enum type. Integer substitution, cross-enum comparisons
and ordering are rejected. To preserve a provider's numeric status,
`toInt(value)` explicitly converts an imported enumeration to a C int.
Out-of-range signed and unsigned codes fail checked access before any
output is committed. Enum arguments are supported on ordinary calls. Lease acquisition and cleanup arguments retain their narrower
scalar restrictions.

### Counted string tables

Declare a `cuint` count immediately before a `CStringList` layout member.
Both offsets and the header type `const char* const*` are checked. Use
`options.names.SetStrings("sample", "buffered");` on a writable local record
to set both fields together. A zeroed record starts with no entries.
The literal form holds 1 to 4096 non-null text literals without embedded NUL bytes.
The compiler gives the strings and table static storage duration. Direct
access to either field and changes to a protected record are rejected.

A checked paired start can accept one `ByteView` after its `LeaseView`.
The scalar input identifies the borrowed lease. The byte payload is copied
once into the new owner and remains valid through rollback and final release.
Use `request.label.SetString(asCString(label));` on a local record in a byte
start to bind a UTF-8 byte sequence with one trailing NUL. An embedded NUL or
missing terminator fails before the foreign call. Frame payloads and writable
local buffers cannot supply this retained pointer.

### Retained string tables

A checked lease start can instead take a final `CStringTable names` argument,
with or without a borrowed parent. Supply a byte packet containing 1 to 4096
consecutive NUL-terminated strings, at most 1 MiB in total. Each terminator
ends one element. Consecutive terminators include empty strings. The caller
chooses the text encoding and must reject embedded NUL within a logical
element before packing it. Missing termination, an empty packet and excess
elements fail before acquisition. The owner copies the packet before indexing
it and retains both the bytes and pointer array until final native cleanup.

```pipe
request.label.SetString(names.At(0));
request.features.SetStrings(names, 1);
```

Here the first element supplies one CString field. The remaining elements
populate a CStringList and its preceding count. For a whole table use a
start index of zero. Both indices require a signed C int in the range
`0 <= index < names.Length`. Out-of-range indices fail before writing the
affected field and unwind resources already acquired within the start.
A zeroed record represents an absent list. A table cannot be supplied to
a frame or read as a raw pointer. The existing single-string ByteView
contract still rejects embedded NUL.

### Fixed array fields and string arguments

A layout may select a read-only scalar array, including an array embedded in
a union. For example, this declaration selects the long words of a client
message on Linux x64.

```pipe
layout XClientMessageEvent(96, 8) {
    clong words[5] from data.l = 56;
}
```

Omit `from` when the declared name is also the direct C field. The compiler
checks the element type, exact length (1 through 4096) and absolute offset.
Read through `words.Length` and `words.At(index)`. An invalid index is a
checked access fault. The enclosing event tag and active member must agree
before reading. Use `toCULong` on a `clong` to preserve its bit pattern when
a C protocol transports an unsigned identifier as a signed long.

An imported `CString` parameter accepts `null` or a text literal without an
embedded NUL. The compiler emits constant, NUL-terminated storage preserving
the literal's UTF-8 bytes. Generated entries do not expose raw string pointers.

Inside a checked frame, a synchronous import may also take `asCString(view)`
where `view` is the operation input `ByteView`. The caller must supply exactly
one NUL at the end, including for an empty string. Missing or embedded NUL
causes a checked access fault before the library call and retires the lease.
The import may only borrow this pointer during the call. This conversion is
unavailable for acquisition, release and stored arguments.

### Iterating imported constants

Use a read-only constant view when a native API expects a sequence of named
values. The order is explicit even when the C enum is sparse.

```pipe
View<ProofChannel> channels = constantView(ProofLeft, ProofRight);
cint index = 0;
while (index < channels.Length) {
    ProofChannel channel = channels.At(index);
    cshort sample = ProofSample(lease.Owner, channel);
    index = index + 1;
}
```

The initializer accepts one to 4,096 imported constants of the declared
element type. The compiler emits immutable static storage. The view can be
indexed during calls without a native borrow. A negative index or an index
at or beyond the length returns the invalid access outcome and unwinds the
active acquisition.

## Unconditional lexical acquisition

For a parameterless pair of C functions that both return `void`, omit
the success comparison. The API must acquire unconditionally on normal
return. A common example is a lock protecting global library state.

```pipe
acquire ProofUnlock void ProofLock();
release void ProofUnlock();

// In the entry body
using (ProofLock()) {
    value = ProofRead(lease.Owner);
} finally {
    ProofUnlock();
}
```

The release runs once on fallthrough, return, invalid access or exhaustion
of the execution budget. The compiler rejects an assignment, a lease,
a different release or nested acquisition of the same lock. This form
does not cover lock functions that report failure or require arguments.

## Transactional character buffers

A direct entry may declare `Out<FixedArray<cchar, 64> > text` together with
scalar outputs such as `Out<cint> length`. The generated entry receives
`char (*text)[64]` and `int *length`. All output storage must be nonnull,
aligned and disjoint from other outputs, dictionaries and reference arguments.
The compiler stages value-initialized outputs and commits them together only
when the entry returns zero. A nonzero return or checked access fault leaves
caller outputs untouched. Native side effects and mutations to `Ref` inputs
are outside that transaction.

An ordinary C import takes a writable buffer as consecutive `Ref<cchar>`
and `cint` parameters. Supply `addressOf(text), text.Length` as a pair.
The provider must respect the capacity and finish using the address before
returning. The entry validates the returned byte count according to the
provider contract. `text.At(index)` checks bounds. `toInt` converts each
plain C character to its unsigned byte value, including embedded zero.
No terminator is implied. Output buffers share the local 16 KiB array budget.

An ordinary import may accept an opaque `Ptr<Context>?` argument. Pass either
a matching live handle or `null`. Required pointers reject null literals.
Use `isNull` to test a pointer field before calling its provider.
The native.x11 TextBuffer fixture covers these output and call boundaries.

## Unsigned resource identifiers

A signed `cint` resource can declare `succeeds !=` a negative `cint`
constant when its release accepts that exact returned identifier as its sole
argument. The identifier remains a resource rather than a copyable scalar.
Zero is a successful resource identifier. Lexical cleanup, early-return rollback,
owner-thread admission and `LeaseStart`/`Lease` ownership use the same rules as
standalone unsigned identifiers. A release annotated with `resourceKey` retains
its existing status-and-key semantics.

For synchronous signed acquisitions, a mutable `Ref<cchar>` argument may name
an operation-local `FixedArray<cchar, N>`. The provider must finish using the
address before returning. The local is protected from further mutable C calls
until the acquired resource is released. The existing 16 KiB aggregate local
storage limit still applies; caller-owned output arrays cannot substitute for
local construction storage.

Initialize such a local with `copyCString(view)` to copy a `ByteView` that
includes its terminal NUL. Capacity, missing terminators and interior NULs are
checked before the acquisition enters its provider. The copy is independent of
the input bytes and can be modified by the acquisition. `zeroed()` remains
available for provider-owned initialization.

A lease retains the returned identifier, not the local character array. Copy
any required scalar or text result before leaving the acquisition. An API that
requires the modified buffer for rollback after that call needs a separate owned
storage lifetime; returning its contents in a reply does not guarantee that a
cancelled or failed invocation publishes them.

For a C API that returns a `cuint` or `culong` identifier, declare
`succeeds != 0` and bind a local of the exact return type in a lexical
`using` block. Zero skips the body and cleanup. A nonzero identifier may
be passed to C calls during that block. It cannot be copied into a scalar
or reassigned. The release takes the same opaque parent handles in order,
then the identifier. Its guard also runs on early returns.

For a persistent unsigned resource, use a direct entry with a
`LeaseStart<Acquisition>` and a `using lease` binding for the returned
identifier. The acquisition takes an opaque entry owner first. Its release
takes that same owner followed by the identifier. A lexical temporary
identifier can supply construction data if the provider finishes using
it before returning. Only the owner and new identifier survive publication.
The SDK exposes the identifier through `identifier(token)` while that token
remains active on its owning thread. A stale or busy lease returns no value.
The provider must never retain pointers to construction records.

A local of a checked trivial C layout can be initialized with `zeroed()`.
Use separate locals for distinct mutable arguments. Their storage shares
the entry's 16 KiB local array budget. The native.x11 IdentifierLease
fixture exercises rollback and cleanup after construction.

## Acquisition and synchronous views

A status-returning `acquire` names its release and declares the checked success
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

## Status-returning opaque handles

Use a trailing `OwnedOut<Ptr<Stream>>` to receive an opaque pointer from
a C function returning a status. Initialize the slot to null and assign
the status to a separate local of the exact imported enum or C integer
type. Declare equality with a matching success constant. A provider
returning failure grants no ownership, even if it wrote a non-null value.
On success the pointer must be non-null. The success block can use the
handle synchronously. Its finally clause releases that same handle once,
including on early return and checked-access failure.

If creation and destruction take a matching optional const context, use
`ConstRef<Allocator>?` immediately before the output and after the
release handle. This form admits only the provider's default null
context. A lexical handle expires at block exit. See the independent
`OutputHandle.pipe` fixture for success, failure and lifetime examples.

Use `toInt(status)` for a checked conversion when reporting an enum status.

```pipe
OwnedOut<Ptr<Stream>> stream = null;
StreamStatus status = Ready;
using (status = Connect(addressOf(options), null, stream)) {
    code = Inspect(stream);
} finally {
    Disconnect(stream, null);
}
```

### Retained output handles

A standalone status-bearing handle may also be acquired in a
`using lease (lease, status = Connect(...))` scope. A successful fallthrough
arms the lease for publication. Early return or a fault rolls back acquisition.
Check the native status even when the entry returned zero. A failed native
status never publishes a token. A child whose release needs a borrowed parent
cannot be retained independently.

Later frames use `lease.Owner`. When a C enumeration accepts an optional
output array of opaque handles, declare `Ptr<Ptr<Stream>>? peers` for its
count-only query. For a synchronous fill with zero indicating success, pass a
zeroed local handle table after the writable unsigned count. A frame can
pass each returned handle directly to a synchronous query.

```pipe
FixedArray<Ptr<Stream>, 3> peers = zeroed();
cuint count = toCUInt(peers.Length);
cint status = CountPeers(lease.Owner, addressOf(count), peers);
if (status != 0 || count == toCUInt(0))
    return 1;
cint first = Inspect(peers.At(0));
```

The table charges pointer slots and length storage to the existing 16 KiB
local limit. Each fill clears the prior prefix. Requests larger than capacity
fail before entry. Excess returned counts, null entries on success and invalid
indices fail the frame. A nonzero status publishes no entries. A single handle
cannot substitute for writable array storage. StreamFrame exercises this
contract with a retained parent and borrowed peers.

### Single borrowed output handles

A synchronous `void` provider may lend one opaque child through its final
`BorrowedOut<Ptr<T>>` parameter. Its first parameter must be an opaque parent
pointer, and every intervening parameter must be a scalar. This declaration
does not acquire ownership and has no release clause:

```pipe
void GetChild(Ptr<Parent> parent, cuint family, cuint index,
    BorrowedOut<Ptr<Child>> child);
```

Inside a live primary `Lease<Acquire>` frame, declare a null local slot, query
using that lease's `Owner` or owned `Child`, and pass the result only to ordinary
synchronous C calls:

```pipe
BorrowedOut<Ptr<Child>> child = null;
GetChild(lease.Owner, toCUInt(0), toCUInt(0), child);
cint status = InspectChild(child);
```

A provider returning a C integer or enum status can take an opaque parent,
a read-only request record and one borrowed output. Bind the record field
that the provider uses for its output count. The compiler sets it to one,
requires the same local record in the call and checks the count again before
entry. The author must identify the correct count field in the external API.

```pipe
BorrowedOut<Ptr<Child>> child = null;
Request request = zeroed();
request.count.SetOutputCount(child);
cint status = RequestChild(lease.Owner, addressOf(request), child);
if (status != 0)
    return status;
cint value = InspectChild(child);
```

Initialize a local with the exact provider status type. A nonzero status
discards any output even if the provider wrote a handle. Report the status
through the owning operation's existing error convention. For a checked
packet that permits retry, write the signed status to the packet and return
zero from the frame. A later attempt to use a failed output faults even if
the status local was reassigned. A request may also use `addressWithRecord`
to borrow fields from live sibling views for the duration of the call.

The compiler clears the native slot before entry and refuses a null result
on success before any subsequent child use or output publication. Once initialized,
the slot is a non-owning borrow for that frame, not a pointer value available to
Source. It cannot be copied into scalars, returned, written to output, used as
an acquisition owner, released, initialized twice or consumed after an explicit
parent retirement. Raw parent entry pointers, read-only LeaseView inputs and
arbitrary storage cannot substitute for the primary live frame. Header and
function pointer signatures remain checked exactly.

Requery on the next frame; no child ticket, destructor, retained address or
native class field is introduced. A provider must lend the child synchronously
under that parent lifetime and must not retain the output slot. Existing parent
thread, generation and busy checks run before provider entry. Null results and
checked execution failures keep existing `-2` invalid-access behavior and do not
publish staged output. The existing NativeLeaseOwner policy retires its parent
on a negative frame outcome; retry therefore opens a new parent and obtains a
new ticket. The borrowed child itself is never independently released.

The `borrowedoutput` native.x11 group exercises a synthetic void provider in
debug and release, including null results, output rollback, retry, wrong-thread
and stale-parent rejection, ordered parent retirement and malformed declarations.
This is local Linux x64 interop qualification, not Vulkan or interactive proof.

### Empty trailing inputs

An ordinary synchronous import can end in a count followed by
`ConstRef<T>?` for a scalar or declared record. The empty form accepts
only `0, null` for a `cint` count or `toCUInt(0), null` for a `cuint`
count. A variable count, a nonzero count or a supplied address is rejected.
This preserves the C signature for APIs with an unused final input array.

### Creating a child that retains a second dependency

An acquisition that already uses a dependent owner may also need a live
resource from another owner. Use `LeaseStart<CreateChild>`, the owner's
`LeaseView<OpenOwner>`, a second `LeaseView<CreateDependency>` of a paired
resource, and a trailing `ByteView`. The primary packet scalar selects the
owner. The payload starts with the second ticket as a native signed 64-bit
integer. Only the remaining bytes are visible to the entry. The entire
packet still fits in 1 MiB.

Use the first view's `Owner` for acquisition and release. In the matching
acquisition, `addressWithHandle(info, info.field, dependency.Child)` binds a
temporary copy of the checked record to the second view's opaque child.
The application selects a compatible pair. The runtime checks each type,
generation and owner thread. It cannot determine API-specific compatibility.
Both parents stay pinned through child destruction. A refused start returns
no child, and a failed publication destroys the child before releasing the
pins. Close the child first, then close either parent.

A child may depend on two through four siblings. Add a `LeaseView` for
each sibling before the `ByteView`. All dependencies must be distinct
paired children of the first view's exact owner. Supply their signed
64-bit tickets in declaration order before the remaining payload.
The runtime checks every link before entry and pins the owner and each
retained sibling until the new child's release.
A linked acquisition may combine a direct opaque pointer and a counted
reference in one temporary record, for example
`addressWithRecord(info, info.pool, pool.Child, info.waits, handleRef(signal.Child, info.count))`.
The direct field must match the linked handle type and the count in the
same record must be one. Neither binding changes the source record.

Use `handleArrayRef(first.Child, second.Child, third.Child, info.count)`
inside an acquisition's `addressWithRecord` to bind a read-only array of
two through four distinct retained sibling handles. Each must match
the field's opaque pointer type. The final argument must be a direct
`cuint` field of that record and equal the number of handles. The provider
can retain the handles but must consume the array itself during the call.
The temporary array counts against the 16 KiB native local storage limit.

For scalar fields in a byte payload, `input.ReadCInt(offset)`,
`input.ReadCUInt(offset)` and `input.ReadFloat32(offset)` copy one native
32-bit integer or IEEE binary32 value at a signed C integer
byte offset. Offsets may be unaligned. Negative offsets and incomplete
fields fail with the checked invalid-access outcome before the value can
be consumed. These reads do not return a pointer.

Use `toFloat(value)` to widen a `cint` or `cuint` exactly to binary64.
For a binary32 field, `toFloat32(toFloat(width))` makes the potentially
rounded conversion explicit. Direct integer arguments to `toFloat32`
remain invalid.

For synchronous inputs that the provider does not retain, append one or
two `CallView<T>` parameters after the retained sibling views and before
the `ByteView`. The total number of retained and call-only siblings
cannot exceed four. Supply their tickets after the retained tickets.
All siblings must be distinct children of the owner. The runtime holds
every sibling through provider return and publication or rollback. Only
the retained siblings stay pinned by the published child. A provider that
keeps a handle beyond the call requires a retained `LeaseView<T>`.

An owned-output factory can also take a nullable opaque handle after
the owner, for example an optional cache. Pass the literal `null` for
that parameter. Use checked sibling bindings for live resources.

Native layouts may use `module`, `import`, `float32` and `uint32` as C field
names. For example, a layout may declare `float32 float32[4] = 0;` and a
caller can write `color.float32.Set(3, toFloat32(1.0));` before passing the
record to C. Ordinary declarations keep the usual identifier restrictions.

An initialized record array can bind a `CallView<T>` child to a matching
opaque pointer field in each row. Supply the child directly as a constructor
argument. The other fields may be scalars, enum values or string literals
without embedded NUL bytes for `CString` fields. Use `tableRef` with a direct
count in the linked acquisition record. These rows cannot be passed as a
mutable table or used by an unrelated import.

For an ordinary import taking one handle and a parallel integer array,
pass `count, handleRef(buffer.Child, count), scalarRef(offset, count)`.
The final field is a `ConstRef` to the exact signed or unsigned C short,
int or long type. The same count must be one before provider entry.
The scalar copy counts against local storage and expires on return.

### Checked sibling frames and single-handle references

A checked frame can operate on one primary paired lease and borrow one to
three read-only sibling leases for the duration of the call. Declare the
primary `Lease<Acquire>` first, then each `LeaseView<AcquirePeer>`, followed
by one `cint` or `ByteView` argument. All acquisitions must describe paired children of
the same owner type. Pass the primary ticket as the packet scalar. The
payload contains each view ticket as a native 64-bit integer in declaration
order followed by the native 32-bit command or the byte payload, with no
padding. The byte form lends only the suffix to the operation. The full
packet including its ticket prefix remains bounded to 1 MiB. A truncated
ticket prefix fails before entry. Check the suffix length in the operation
before reading command-specific fields.

A synchronous foreign call in this frame can use `addressWithRecord`
to bind a direct pointer field to a sibling's `Child` of the exact declared
type. Only the temporary argument copy receives the pointer. The callee
must finish using the pointer before returning. Acquisitions that retain
siblings use linked starts instead.

The runtime checks distinct, live tickets and the identity of the shared
parent before entering the operation. Each admitted view stays borrowed
until the inner call returns. A failure that retires the primary does not
retire its peers. A read-only view can refer to a sibling pinned by live
children. The primary must still have no child pins, because even a
non-closing primary operation may fault and retire it. Reentrant calls
cannot borrow the same active leases.

For a synchronous C parameter of type `ConstRef<Ptr<T>>`, pass
`handleRef(lease.Child, count)` immediately after that same integer count.
The count must be one at execution. The compiler lends the address of a
temporary handle copy for the call. An `addressWithRecord` field can use
the same expression with a count field of that local record. The author
must select the count corresponding to that field in the external API.
The original record remains unchanged. These references cannot escape the
call or substitute for an output buffer.

The checked error profile below also applies to sibling frames and frames
that use `handleRef`. The `siblings` group in `native.x11` covers parent
identity, aliasing, stale views, reentry, single-handle count violations,
output rollback and peer lifetime.

### Preserving an imported enum across a linked acquisition

A successful paired checked lease start can retain one native enum value
inside its acquisition body with `rememberEnum(lease, selected)`. A dependent
start reads it through `readEnum(source, ChannelLeft)`. The constant specifies
the exact imported enum type. Its numeric value is never used as a fallback.
An uninitialized slot or a different enum type causes a checked access
failure before the dependent provider runs. The original resource remains
available. A second write in the same start fails and rolls back the start.
The enum is stored by value, without a pointer to the acquisition record.

### Parent-owned retained output slots

For a parent that releases all of its native children on close, the checked
scalar frame can retain one write-once bounded output batch. Declare a local
`RetainedOut<FixedArray<Ptr<Command>,2>> commands = retainedSlots(lease);`.
The primary lease must own a paired opaque child. Extents from 1 through 64 are
admitted. The storage schema includes
the opaque handle type and extent and must remain the same across frames.

The fixed-count C provider takes the lease owner, an immutable local metadata
record and the retained output. Its result is a C integer or enum with zero
for success. Declaring `RetainedOut` promises that the parent releases all
produced resources, that the provider writes at most the declared count, and
that a nonzero result leaves no escaped allocations. It does not declare a
separate acquisition, ticket or free operation.

```pipe
RetainedOut<FixedArray<Ptr<Command>,2>> commands = retainedSlots(lease);
AllocationInfo request = zeroed();
request.count.SetOutputCount(commands);
cint status = AllocateCommands(lease.Owner,
    addressWithHandle(request, request.pool, lease.Child), commands);
writeCInt(status);
return 0;
```

`SetOutputCount` binds a direct local `cint` or `cuint` field to that output's
extent. The provider call must use that same record and bind its opaque parent
field to the owning lease's `Child`. The compiler checks both identities and
the runtime checks the count still equals the extent before entering C.
Missing, repeated or mismatched bindings are refused. Original pointer fields
stay null. Published and pending arrays plus their checked representation
overhead count against the unchanged 16 KiB record/array allowance.

A counted provider takes the owning pair directly, followed by a
`Ref<cuint>` capacity and the retained output. Pass the address of a local
unsigned count initialized to the full extent. A successful provider must
report between one and that many handles. Only this prefix becomes visible.
The same parent-release and no-escape guarantees apply to both forms.

```pipe
RetainedOut<FixedArray<Ptr<Command>,3>> commands = retainedSlots(lease);
cuint capacity = toCUInt(commands.Length);
cint status = ListCommands(lease.Owner, lease.Child, addressOf(capacity), commands);
writeCInt(status);
return 0;
```

The slots clear before provider entry. Nonzero native status returns unchanged
without publication and may retry on the same parent under the declared
no-escape guarantee. Source can report the signed status in its packet and
return zero to preserve that parent. Zero native status requires every reported slot
to be nonnull and distinct. The complete batch stays private until the entire
owning frame returns zero. A successful allocation followed by any nonzero
frame result cannot roll back independently and therefore retires the parent.
Malformed successful output also retires the parent. Only parent close releases
native objects, including partially produced or duplicate malformed results;
the compiler never invents an element destructor or explicit free call.

Later frames inspect `commands.IsPublished` and can pass `commands.At(index)`
to ordinary synchronous C calls. `Length` is the fixed extent. `Count`
is zero before completion and then equals the number of valid handles.
Reading before completion, beyond this count or after retirement is refused.
Reallocation after publication fails before C entry. An idempotent application
can skip its allocation when `IsPublished` is true. No raw address or element
value can be copied into Source state, published as output, used to acquire
ownership or retained independently of the parent. Normal close retains its
existing positive stage and signed diagnostic packet behavior.

In a linked start, the second view can borrow its dependency's published
batch. Declare the same handle type and extent as the owning frame. A read
does not initialize storage. The compiler rejects filling the borrowed
batch or binding its count. An unpublished batch, mismatched schema or
out-of-range index fails before provider entry. Use the element only in a
checked argument, for example
`addressWithHandle(info, info.command, commands.At(index))`. The new
resource pins the dependency until its own release.

### Staging one pool-owned handle

A pool that keeps previously allocated children alive can expose its most
recent child to another synchronous frame. Declare the same single-slot
schema in both frames.

```pipe
RetainedOut<FixedArray<Ptr<Command>,1>> current = stagedSlot(pool);
```

In the owning frame, call `current.Discard()` before replacing the reference.
Discard does not free a child, reset the pool or undo work that already uses
the child. It refuses to discard a pending allocation. After a successful
native reset, discard the reference before returning from the frame. If
allocation fails after discard, no earlier reference becomes visible again.

Use the fixed-count form of `SetOutputCount`. For `addressWithRecord`, bind
the first pointer field to `pool.Child` and supply any additional checked
fields in the same call. A successful allocation permits `current.At(0)`
inside a synchronous record argument in the creating frame. Publication
requires successful frame completion. A malformed success or a later frame
failure with an allocation pending retires the pool.

A joined frame may use a matching `LeaseView` to read the published slot.
It cannot discard or populate it. The ordinary write-once batch and staged
slot have distinct schemas, even for the same type and extent. Neither
exports a pointer or creates another resource ticket.

For a bounded set of independent references, use
`RetainedOut<FixedArray<Ptr<Command>,1>> slot = stagedSlot(pool, index, 6);`.
The signed `cint` index selects one slot. The capacity must be a literal
from 1 through 64. The handle type and capacity identify the schema, which
is distinct from the unindexed form. Each slot still holds one child.
The full capacity counts against the existing storage budget.

Discarding a selected reference leaves the others intact. Discard every
affected reference when the pool resets. Joined frames may read only a
published selection. A successful owner frame publishes its pending slots
together. Failure with a pending allocation still retires the owner.

These checked frames distinguish retirement on failure from pre-entry
refusal without changing `NativeError` or the C dependency ABI. Bit 40 of the
checked error code marks retirement of the matching generation on its owner
thread; the lower 40 bits preserve the original primary code. All checked C
status encodings, including the `INT_MIN` failure, fit within 33 bits. Use the
installed `NativeLeaseOutcome.IsRetired(error)` and
`NativeLeaseOutcome.PrimaryCode(error)` Source helpers for this explicitly
selected error profile. Admission, busy, wrong-type and stale refusals do not
claim a new retirement. Source clears its ticket when the actual retirement
signal is present; it preserves the ticket on a pre-entry failure. Explicit
successful close already has its normal terminal semantics.

The `retainedslots` native.x11 group owns synthetic extent-2/3, publication,
retry, malformed output, stale/type, retirement-signal and parent-only cleanup
checks. `retainedslotsmacros` independently includes Xlib-style `Success` and
`Status` macros before SDK headers. These are bounded local compatibility
fixtures; engine and real-device acceptance remain separate.

### Child resources and borrowed creation arguments

A child acquisition may take a leading opaque parent handle. Its release must
receive the same parent followed by the child and any default context. A
different handle of the same type is rejected. For a creation record that
needs a pointer to a live owner, use
`addressWithHandle(request, request.source, source)` as a const input to the
acquisition. Only a temporary copy receives the pointer. The C function must
consume the copy synchronously. The original record remains unchanged.

A pair of status-returning acquisitions can own two opaque output handles
together. Use a single `LeaseStart<Create>` tagged with the child acquisition.
The outer `using lease` acquires the parent into its own `OwnedOut<Ptr<T>>`
slot. The inner `using lease` must pass that exact parent as the first
argument to `Create`. Each scope declares its own matching release. The
child becomes visible only after both calls succeed, the handles are non-null
and execution reaches the end of the inner scope.

Later frames use `lease.Owner` and `lease.Child` with the types of the two
acquired handles. Early return, frame failure, explicit close and abandonment
release the child before its parent. An unsuccessful child acquisition leaves
only the parent to unwind. The PairedHandleStart and PairedHandleFrame fixtures
exercise repeated use, thread ownership and stale tickets.

Direct SDK entries support the same nested parent and unsigned child acquisition
as checked operations. The parent must be acquired before its child. Failed
child setup rolls back the parent. Direct callers can also continue to supply
a borrowed parent whose lifetime they manage separately.

Use `addressWithLease(request, request.parent, request.child, lease)` to bind
a live pair in one temporary creation record. The pointer and unsigned field
must match the same frame's owner and identifier types. Both fields must
belong to the supplied record. PairView exercises this with a full-width
unsigned identifier and verifies the original pointer remains null.

## Writable mappings on a paired lease

Use a mapped output when an API lends writable memory and requires unmapping
with the same two handles. The primary lease owns both handles. A mapped address
cannot be returned, stored in a source variable or passed to another C call.
The provider must guarantee that success exposes at least the requested number
of writable bytes until unmap, and that a failed call acquired nothing.

```pipe
acquire Unmap MappingStatus Map(Ptr<Device> owner, Ptr<Allocation> allocation,
    culong offset, culong length, cuint flags, MappedOut<byte> data) succeeds == MappingOk;
release void Unmap(Ptr<Device> owner, Ptr<Allocation> allocation);
```

The mapper returns a C int or an imported enum whose success value is zero.
The last parameter must be a C `void**`. The release returns void. Both
handles come from a single live paired lease. Use the following operations
in checked frame methods. Each statement illustrates a separate call.

```pipe
cint status = mapBytes(allocation, Map, offset, length, flags);
cint written = copyMappedBytes(allocation, Map, destinationOffset, input);
cint closed = unmapBytes(allocation, Map);
```

Use unsigned long offsets and length, unsigned int flags and a synchronous
`ByteView` input. Check the returned status before using the mapping. The
length is an explicit byte count. Zero and wrapping ranges are rejected.
A failed provider status passes through unchanged. A successful provider
must supply a non-null address. The new mapping becomes available to later
frames only when its creating frame returns zero. A failed creating frame
retires the allocation and unmaps before child cleanup.

Copies use an offset relative to the start of the mapping. The entire input
must fit before any bytes are written. A later frame failure cannot reverse
writes already made to provider memory. Explicit unmap ends access. Closing
an active lease implicitly unmaps first. Each allocation can map successfully
once, and cannot also retain a batch of opaque handles. The provider remains
responsible for memory coherence and any synchronization required by its API.

## Allocated output buffers

Some C calls return a status and write a separate allocation to a trailing
`unsigned char **` argument. A lexical `using` can own the allocation. Declare
`OwnedOut<byte,culong>` when the provider supplies native unsigned long items
through that byte pointer. The first type names the ABI storage. The second
names the scalar item type, excluding Boolean. Verify the provider's format
and count before borrowing. The compiler checks the signature and the view
bound. The API must guarantee storage for the declared number of items.

```pipe
acquire ReleaseBytes cint AllocateWords(cint mode, Ref<culong> count,
    OwnedOut<byte,culong> data) succeeds == 0;
release void ReleaseBytes(ErasedPtr<byte> data);
```

```pipe
OwnedOut<byte,culong> data = null;
cint status = 1;
using (status = AllocateWords(mode, addressOf(count), data)) {
    borrow (View<culong> words = data, toInt(toCUInt(count)), 4) {
        if (words.Length != 0)
            writeCULong(words.At(0));
    }
} finally {
    ReleaseBytes(data);
}
```

The slot starts null. Only the success body can inspect it or borrow a
bounded read-only view. Reads copy the scalar representation without requiring
an aligned pointer. The guard releases any nonnull output, including an
allocation written on a failed status, then clears the slot. The release
function accepts a single erased byte pointer and returns void or a captured
C integer status. The C API must leave null or a releasable allocation on
every return path.

## Returned record arrays

A pointer to a declared C layout can be acquired lexically when its exact
release is declared. The returned pointer lives until the end of the block.
A null result skips both the body and release. A count written through
`addressOf(count)` may drive a bounded view of that array. The acquisition
protects the count against mutation until release. Between borrows, pass the
acquired pointer to a synchronous query or a nested record acquisition that
expects that layout. Individual rows cannot escape as pointer arguments.

```pipe
cint count = 0;
using (Ptr<Parent> records = Get(addressOf(count))) {
    borrow (View<Parent> rows = records, count, 16) {
        if (rows.Length != 0) {
            borrow (View<Ptr<Base> > items = rows.At(0).items, rows.At(0).count, 8) {
                if (items.Length != 0) {
                    borrow (Derived item = items.At(0) when tag == Kind) {
                        result.Add(item.key, [item.x, item.y]);
                    }
                }
            }
        }
    }
} finally {
    Release(records);
}
```

A tagged borrow checks the first `cint` field against an imported `cint`
constant. Both layouts must declare this field at offset zero. A different
tag skips the block without accessing the larger record. The foreign API
must guarantee that a matching tag identifies a live, sufficiently large
record of the declared type. Null or misaligned pointers fail checked access.
See the [complete declaration](../../workflows/native.x11/assets/RecordArray.pipe).

## Direct dictionary parameters

Direct object entries accept a read-only `Dictionary<K, V>` or a staged
`Out<Dictionary<K, V> >`. Use a C integer key and either a scalar value
or a `FixedArray` of 1 to 4,096 scalars. Pass the matching
`pipelang::native::NativeDictionary<K, V>` by pointer, with `std::array`
for fixed arrays. Include `pipelang/native_dictionary.hpp` and use the
same C++ standard library ABI for the object compiler and its caller.
The caller must provide disjoint, valid containers and exclusive access
for the call. Dictionary parameters cannot cross the packet boundary.

`ContainsKey` tests membership. `At` returns a scalar or a read-only view
of a fixed row. Missing keys and invalid indices fail checked access. An
output starts empty. Use `Add` with a value or a complete row literal.
The entry stages up to 4,096 rows and rejects duplicate keys. On a zero
return the runtime swaps the staged dictionary into the destination after
lexical cleanup. A nonzero return, allocation failure or checked fault
leaves the original destination unchanged. The entry's step budget still
applies across nested loops.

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
armed acquisition. A start entry has one acquisition site for its declared resource.
The checked operation form also supports an owned parent for a numeric
resource, as described below. Frame entries can pass `capture.Owner` to checked C imports. The owner
pointer comes from the acquisition. `endLease(capture)` requests release
after the frame has unwound its lexical resource scopes.

A counted resource can also use one integer or Boolean key in place of a
pointer. Declare matching scalar arguments and identify the key on release.

```pipe
acquire ReleaseReference cint AcquireReference(cuint key) succeeds == 0;
release void ReleaseReference(cuint key) identifies(key);
```

```pipe
using lease (lease, status = AcquireReference(REF_A)) {
} finally {
    ReleaseReference(REF_A);
}
```

Each successful acquisition must provide an independent reference, including
repeated acquisitions for the same key. The cleanup key must be a constant
or literal. The compiler compares the keys before entering the provider.
The ticket retains the cleanup action. A frame can call `endLease(lease)`
but cannot read an owner pointer or numeric handle.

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

### Exclusive final cleanup of a numeric pair

When the external API explicitly permits both releases on another thread,
a direct host may use `NativeTransferablePair<Owner, &Acquire, &Release>`
from `<pipelang/native_transferable_pair.hpp>`. The host must serialize all
access and keep the provider loaded through cleanup. Construct, start and
borrow on one thread. A failed start rolls back before retry. A successful
start publishes exactly one owned parent and unsigned child. Other shapes
are unwound. No ordinary lease token escapes.

Finish all borrows before transferring exclusive ownership for final cleanup.
The receiving thread may only close or destroy the pair. A confirmed external
destruction on the original thread must be reported with
`childDestroyed(identifier)` before handoff. This invalidates both borrows,
keeps the parent alive and prevents duplicate child release. Close returns
independent cleanup statuses and cannot be repeated. Ordinary lease, frame
and ticket thread checks are unchanged.

The X11 workflow provides an installed-SDK reference. It exercises the C
calls, caller-owned output, sparse valuators, cancellation, partial failure,
and capture across bounded frames without requiring a running display.
[Native X11 workflow](../../workflows/native.x11/README.md)

## Ownership of opaque returns

An acquisition returning `Ptr<T>` for an opaque C type can declare
`succeeds != null`. Its release takes just that pointer. For example, with
`TemporaryOwnedHandle.h` and `opaque ProofHandle`, declare the following imports.

```pipe
acquire ProofClose Ptr<ProofHandle> ProofOpen(cint mode) succeeds != null;
release cint ProofClose(Ptr<ProofHandle> stream);
cint ProofRead(Ptr<ProofHandle> stream);
```

The local belongs to the successful body and its matching cleanup.

```pipe
cint closed = 0;
cint result = 17;
using (Ptr<ProofHandle> stream = ProofOpen(mode)) {
    result = ProofRead(stream);
} finally {
    closed = ProofClose(stream);
}
```

Null skips both blocks. A successful acquisition runs cleanup once on fallthrough,
early return or budget exhaustion. An early return retains its original outcome.
A release status is available after fallthrough. The handle cannot be reassigned,
returned, retained in another local or used after the scope. Imported functions
accepting the handle must respect its lifetime. Each successful acquisition must
transfer independent ownership. Mutable storage arguments are excluded.

A start entry can also retain a returned handle across calls with scalar
arguments. Opaque pointer acquisitions may also accept a string literal or
`null` for a `CString` parameter. A checked start operation with a single
`ByteView` payload can also pass `asCString(name)` directly to its opaque
handle acquisition. Supply exactly one trailing NUL and no embedded NUL.
The operation copies at most 1,048,576 input bytes before acquisition. The
copy remains valid through release, including rollback or owner shutdown.
A frame's byte view still expires when its synchronous call ends. The acquisition symbol identifies the lease type. The returned
pointer supplies the owner, including for an acquisition with no arguments.

```pipe
public static cint Run(LeaseStart<ProofOpen> lease, cint mode) {
    cint result = 1;
    using lease (lease, Ptr<ProofHandle> stream = ProofOpen(mode)) {
        result = 0;
    } finally {
        ProofClose(stream);
    }
    return result;
}
```

The body must fall through and the entry must succeed to publish a token.
A null result skips the body and release. Return an explicit failure in that
case. A frame entry accepts `Lease<ProofOpen>` and reads `lease.Owner` until
`endLease(lease)`. The SDK reports cleanup status separately and invalidates
the token on close. The same thread, rollback and budget rules described above
apply. Both forms use the Linux x64 synchronous checked C object profile.

## Calling a checked object from an ordinary application

On Linux x64, add `--c-interop-operation counter_start` and
`--c-interop-include "$sdk/include"` to the checked object command.
The compiler emits the selected C entry alongside an operation and its
signature marker for the [installed dependency ABI](pipelang-installed-native-dependencies.md).
Archive those objects, declare their operations and pin the archive and
manifest digests. The ordinary source root imports `PipeLang.Native` and
calls `Native.Call`. Only the separately compiled object uses `extern C`.

For an optional Linux x64 system library, add
`--c-interop-module libExample.so.1` to each checked object. Select the
versioned soname at build time. Paths and unversioned libraries are rejected.
Use a dynamically linked host and its trusted system loader. The dependency
manifest pins the generated provider archive. It does not pin the bytes of a
library selected by the host at runtime.

The compiler keeps the direct entry private. On first use per receiver,
the operation loads the library locally with immediate resolution and
checks every declared import before executing the source body. Repeat
`--c-interop-require-source Companion.pipe` for up to 32 companion operation
files to require their imports too, with at most 256 companion names.
Compile companions separately against the same headers to check their types.
A missing module reports native error 8589934592. A missing symbol reports
8589934593. Neither publishes a ticket. First use can block on the loader,
so prepare outside locks before relying on a cached operation.

Each resolved operation keeps a module reference for the receiver or
application lifetime. A registry holds up to 128 such references in addition
to the resource ticket limit. Disposal retires resources before unloading
code, including when a hosted receiver is dropped on another thread.
A failed operation may leave its successfully resolved module available for
subsequent calls. Imports from different sonames have distinct lease types.

| Checked parameters after the implicit owner thread | Packet contract |
|---|---|
| None or one `cint` | Empty bytes. Scalar is zero for no argument or the signed input. Returns the nonnegative status in the scalar. |
| `LeaseStart<F>`, `ByteView` | Zero scalar. The input packet supplies the bytes retained for this ticket. Returns a resource ticket on success. |
| `LeaseStart<F>`, `cint` | Empty bytes and a signed input scalar. A successful start returns a resource ticket. Positive failure statuses become error codes. |
| `LeaseStart<F>`, `cint`, `cint` | First argument in the scalar, second in four little-endian bytes. Returns a resource ticket on success. |
| `LeaseStart<F>`, three `cint` values | First argument in the scalar, next two in eight little-endian bytes in declaration order. Returns a resource ticket on success. |
| `Lease<F>`, `ByteView` | Ticket in the scalar. The operation borrows the input bytes for the duration of the call. |
| `Lease<F>`, one to four integer fields | Ticket in the scalar. Pack the fields in declaration order, little-endian without padding. Each `cint` or `cuint` occupies four bytes and each `clong` or `culong` occupies eight on Linux x64. Returns the frame status. |
| `Lease<F>`, `Ref<T>` | Ticket in the scalar and empty bytes. Reserve at least the size of T. Only status zero publishes the complete record. |

An opaque returned handle accepts a `void` or `cint` release. If a frame calls
`endLease` and returns zero, the reply scalar contains the signed release
status, including negative values. The caller interprets this status according
to the library contract. A nonzero frame result or acquisition rollback keeps
its original outcome. Cleanup consumes the ticket even when release reports
an error. Never retry release. Shutdown cleanup has no reply.

The SDK identifies a ticket by the owner type and acquisition and release
functions. The raw address
never enters the packet. Use `endLease` in a frame to retire a ticket.
The application runtime also releases unpublished or abandoned tickets.
By default only the application main thread can run these operations.
For libraries that permit an owning worker, compile each participating
operation with `--c-interop-hosted-owner`. This also admits a synchronous
call on the thread owning the hosted receiver. The runtime checks the
active request and the receiver's resource registry before the provider
resolves imports. Each owner resolves optional imports on its own thread.
The binding must be released or its resources retired there. The runtime
defers foreign disposal to an owner boundary or owner exit.

A raw call on a worker and an async worker call still fail before entering
the checked body. Use `operationCancelled()` outside
a borrow to poll the active request during bounded work. Calls to external
libraries remain synchronous.

### Owned parent and numeric child

Use one ticket when a nonzero `cuint` or `culong` can only be released through
the opaque owner that created it. In a checked operation, declare the lease
using the child acquisition. Bind the parent with an outer `using lease` and
pass that binding as the first argument of the nested acquisition. Both
release functions must return `cint`.

```pipe
public static cint Run(LeaseStart<ChildAcquire> lease, cint mode) {
    cint status = 11;
    using lease (lease, Ptr<PairOwner> owner = ParentOpen(mode)) {
        status = 12;
        using lease (lease, culong child = ChildAcquire(owner, mode)) {
            status = 0;
        } finally {
            ChildClose(owner, child);
        }
    } finally {
        ParentClose(owner);
    }
    return status;
}
```

The parent is armed immediately. Only fallthrough of the child body requests
publication. A denied child, an early return from its body, a nonzero start
outcome or a checked fault unwinds the resources already acquired. The child
is released first, even at shutdown. In a frame, pass `lease.Owner` and
`lease.Identifier` directly to checked imports. The identifier also supports
equality and inequality with a scalar of its exact unsigned type.

A paired frame containing `endLease` takes a leading `cint` command and requires four bytes of
exclusive output capacity before admission. On a zero frame outcome the reply
scalar is the signed child status and the four little-endian bytes encode the
signed parent status. Interpret each with the corresponding library contract.
A nonzero frame outcome keeps priority. Closing consumes ownership regardless
of either status.

For a library that reports the child was already destroyed, a checked
frame whose first field is `cint` can return `endLeaseAfterChildLoss(lease, 17)`.
Use this terminal form only after confirming external destruction of this
exact child. The second argument must be a nonnegative `cint` literal.
The frame retires the ticket without calling the child release. The parent
still closes once. The literal becomes the reply scalar and the parent's
signed status replaces any earlier packet as four little-endian bytes.
The runtime requires that capacity before entering the provider even on paths
that might return an ordinary packet. Use normal `endLease` when the child
is still owned.

When a dependent resource still needs the parent, return
`retainParentAfterChildLoss(lease, 17)` instead. This form has the same
admission checks. The returned scalar identifies the loss, with no
parent cleanup status yet. The ticket remains live for cleanup only.
Ordinary frames and borrowed views cannot access the lost identifier.
Use a paired scalar frame with `endLease(lease)` and no lease member
access to finish cleanup. Its four-byte output reports the signed parent
status. There is no child status because the child was already lost.
Abandonment also retires the remaining parent without releasing the child.

### Identifier and buffer arguments

During lexical acquisition of an unsigned identifier, the constructor can
borrow local records and live temporary identifiers from outer scopes. Supply
the parent owners first, followed by any temporary identifiers from the same
parents. A temporary may serve multiple input roles. Release the original
parents and the newly created identifier in the declared order. The outer
guards still release their own identifiers after the inner cleanup.

A standalone unsigned identifier acquired with `succeeds != 0` may use a
single-argument void release. The lease retains the identifier and supplies
it as `lease.Owner` inside the checked frame. Release receives the acquired
identifier even when publication fails. Use `ConstRef<T>` for a C parameter
of type `const T *` that borrows a record via `addressOf`. Use `toByte`,
`toCShort` and `toCUShort` to narrow a `cint` for record fields or C arguments.
For example, `toCShort(value)` admits -32768 through 32767. Values outside the
destination range fail the operation before the C call.

`toCUInt` checks that a `cint` or `culong` is in range before conversion.
Combine `clong` mask constants using `|`, `&` and `^` without narrowing them.
A mutable local such as `FixedArray<cchar, 64> text = zeroed();` can be passed
as `addressOf(text), text.Length` to a synchronous buffer import. Check the
returned count before reading the initialized prefix. `toInt(text.At(index))`
reports the unsigned byte value even on targets with signed char.

Use `record.words.Set(index, value)` to fill a fixed scalar array field of a
local record. The index must be a `cint` within the array and the value must
match the declared element type. A negative or oversized index fails the
operation before the write. `toCLong` checks that a `culong` fits the signed
destination before conversion.

For a fixed array of records, `record.samples.Set(index, sample)` accepts a
local record of the exact element type with only scalar or enum fields.
The operation checks the index once and copies the declared fields by
value. Other elements and undeclared fields stay unchanged. A borrowed
element obtained through `At` cannot serve as the source.

A Linux x64 host that already owns a parent and numeric child can compile a
direct `Lease<F>` frame with `--c-interop-borrow-identifier`. After the owner
thread, pass the opaque parent pointer and the exact `cuint` or `culong` child
from the acquisition signature, then up to four integer inputs or one ByteView. The caller
must verify the association and keep both alive throughout the call. The
entry returns -1 on another thread and -2 for a null parent or zero child.
It exposes only `Owner` and `Identifier`, never adopts or releases the pair,
and cannot end a lease. Checked operations still require managed tickets.

Direct `Lease<F>` frames with a single `ByteView` payload take
`const void *data, unsigned int size` after the frame context or borrowed
pair. The caller keeps the input readable and stable throughout the call.
The view and its checked slices expire on return. A nonempty null view,
more than 1 MiB or overlap with reply storage returns -2 before provider
access. An empty view may have a null pointer. `asCString` requires one
final zero byte and no earlier zero bytes. The usual negative frame outcome
retires an owned lease. A borrowed frame never releases the caller's pair.

For a fixed signed integer reply, also pass `--c-interop-output-words N`
and append an `int (*reply)[N]` argument to the direct entry. The caller
provides aligned writable storage for exactly N integers, separate from the
parent. The compiler charges four bytes per word against the existing
16,384-byte local storage limit. A null or misaligned destination returns
-2 before provider access. Each `writeCInt` stages one word. Only a zero
status with exactly N words publishes the reply after lexical cleanup.
Overflow and short success return -2. Provider errors preserve their status
and leave the destination untouched. Without either reply option the
borrowed entry retains its status-only ABI.

For a variable number of mixed scalars, use `--c-interop-output-bytes N`
instead of the word count. Append `unsigned char (*reply)[N]` and
`size_t *length` as separate writable destinations, disjoint from the
parent. A null destination, an unaligned length or overlapping destinations
return -2 before provider access. The positive byte capacity counts against
the same local storage limit. Scalar writes pack native values in order
without padding. Read potentially unaligned fields using memcpy. A zero
status after lexical cleanup publishes only the written prefix and its
byte length, which can be zero. Overflow returns -2. Errors leave both
destinations unchanged. The caller owns the buffers for the entire call.

For a synchronous `Ref<T>` argument that requires a paired lease identifier,
pass `addressWithIdentifier(record, record.nested.child, lease.Identifier)`.
The second argument names a field of that same local record with the exact
identifier type. The compiler inserts the live identifier into a temporary
copy. Changes by the callee stay in the copy and the pointer expires at the
end of the call. The callee must never retain this pointer.

For an API that reads packed integer elements through `const unsigned char *`
and takes a signed element count, declare `ConstElements<culong>` followed by
`cint`. Initialize a local `FixedArray<culong, 2> words = [first, second];`
and pass `words, words.Length`. Counts are in elements. The array uses native
byte order and must have the declared number and type of values. Supported
element types are signed and unsigned C short, int and long. The read-only
array shares the 16384-byte local storage budget and is borrowed only for
the synchronous call.

A `ByteView` is a synchronous input of at most 1 MiB. Declare the imported
pointer and byte count as adjacent `ConstBytes` and either `cuint` or
`culong` parameters, matching the installed C declaration exactly. The
count follows the pointer unless the pointer is the final parameter.
For a trailing `cuint offset, cuint size, ConstBytes data`, pass
`offset, input.Length, input`. Only the adjacent size is a byte count. For a
`cuint` count, pass the view and its own `.Length`. For a `culong` count,
pass the view and `toCULong(view.Length)` together. The compiler refuses
unrelated or altered lengths. `toCULong` widens an unsigned C int without
truncation; `toInt(clong)` checks the full value before narrowing to a C int. The library must copy any data it needs beyond the call.

For a synchronous C input declared as `const unsigned char*, int`, use
`ConstByteData bytes, cint count`. Pass the view followed by
`toInt(view.Length)`. The checked conversion and count must refer to the
same view, including when the input is a slice.

In a checked frame, use `ByteView body = input.Slice(4, 32);` to separate a
command header from a fixed-size payload. Offset and length are signed C
integers. Both must be nonnegative and the complete range must fit the
source view. An empty range at the end is valid. The slice borrows the
same input until the frame returns. Pair it with its own `body.Length`.
Acquisitions cannot retain a slice.

Copy scalar values directly from a borrow into a packet with `writeCInt`,
`writeCUInt`, `writeFloat32`, `writeCLong`, `writeCULong` or `writeFloat`.
Each writer requires its exact type. On Linux x64 the first three write
four little-endian bytes and the last three write eight. The floating-point
writers preserve the scalar representation, including signed zero. Read
binary32 using `float32.FromBits` on an unsigned 32-bit word and binary64
using `float.FromBits` on a signed 64-bit word in an ordinary consumer.
No foreign call is allowed
inside the borrow. If the packet fills, the operation fails and lexical
cleanup runs before control returns to the caller.

For a variable-length response, use separate `writeCInt(value)` and
`writeCString(getName())` statements. A signed integer occupies four
little-endian bytes. Use `writeCUInt` for an unsigned four-byte value.
An imported `CString` result denotes a borrowed
`const char *` to a NUL-terminated string. The operation copies the bytes
immediately, without the terminator, after a signed length. Null has length
-1 and an empty string has length zero. Reserve room for each length.
An output that exceeds the caller's capacity fails the operation. No partial
packet is published. These writes cannot be combined with a typed output record.

Checked operations support multiplication of two `cint` values. A product
outside the signed range causes an invalid access outcome before publication.
Use `cuint` operands for both the value and the count of a left or right shift.
Counts must be less than the width of `cuint` (32 on Linux x64). Unsigned left
shifts discard high bits. Right shifts fill with zero. A count outside the
range fails before evaluating the native shift.

Use `hasCString(getName())` to check for a nonempty string and
`matchesHandle(lookup(id), handle)` to check pointer identity without
retaining a borrowed address. A start operation may acquire its lease inside
a parameterless lock scope with an unconditional void unlock. The lock
ends within the operation even when the lease outlives it. Conversion from
`cuint` to `cint` with `toInt` fails for values above the signed maximum.

Output records must be trivially copyable aggregates containing contiguous
`cint` fields in declaration order. Each field occupies four little-endian
bytes. The compiler rejects undeclared bytes, padding, pointers and other
field types. The operation validates input and output sizes before entering
the body. Failure codes starting at 2^32 denote an invalid packet, wrong
thread, resource exhaustion, stale ticket and a missing start token, in that
order. A negative checked status becomes 2^32 + 4 plus its absolute value.

Run the native.x11 workflow with `PIPELANG_X11_LINK_SDK`,
`PIPELANG_X11_LINK_SHA256` and `PIPELANG_X11_LLC` alongside the exact
compiler SDK and proof settings to include the installed application test.
Without the link inputs a focused legacy run reports that test as skipped.
The default workflow and the hosted services group require all three inputs.

### Local buffers for synchronous calls

A checked entry can build a zero-filled fixed byte array with
`bitMask(firstBit, secondBit)`. Each `cint` index sets the low-order bit
numbered from zero within its byte. An index outside the array returns
invalid access before the provider call. Repeated indices are harmless.

For a read-only counted enum list, initialize a local
`FixedArray<Mode,2> modes = [ModeA, ModeB];` with values of the declared
C enum. Bind a matching `ConstRef<Mode>` field with
`addressWithRecord(request, request.modes, tableRef(modes, request.count))`.
The direct unsigned count must equal the array extent before provider entry.
The compiler verifies a four-byte enum ABI and charges each element against
the 16 KiB local storage allowance. The array is valid only during the call.

A fixed array can snapshot prepared local records of the exact element
type. For example, `FixedArray<Sample,2> rows = [first, second];` copies
each row at initialization. Later changes to either local leave both rows
unchanged. Only declared scalar fields, enum fields and fixed scalar arrays
are copied. Unexposed members remain zero-initialized. Records containing
pointers, nested records or references cannot supply snapshots. Borrowed
or protected storage cannot supply one either.

Bind the snapshot to a matching `ConstRef<Sample>` field with
`addressWithRecord(request, request.rows, tableRef(rows, request.count))`.
The count must equal the extent. Both source records and the array count
against the same 16 KiB local limit. The sibling views fixture checks
array member paths and independent snapshots in both profiles.

A fixed array of layout records can also use one constructor per row.
The arguments follow the checked field declaration order. A byte pointer
requires the matching earlier local buffer, supplied as adjacent
`buffer.Length, addressOf(buffer)` arguments. Other fields require exact
scalar values. Total local array storage per entry is limited to 16 KiB.

Pass a record array to a synchronous C import as
`addressOf(rows), rows.Length` for consecutive `Ref<Record>, cint`
parameters. The compiler rejects acquisition and release calls with tables.
As with other mutable C references the provider must respect the declared
bounds and must not retain addresses after returning. See the LocalTable
fixture in the native.x11 workflow.

### Observing C errors

With an explicit `include "errno.h";`, a checked C entry can read the current
thread's integer error using `cint failure = readErrno();`. Capture it directly
after a call whose failure convention documents errno. Another C call may
overwrite it, and a successful call can leave an earlier error in place. The
observation neither clears errno nor exposes a pointer to the thread's storage.
Use declared constants such as `constant cint EINTR;` to interpret a failure.

## Retained construction storage and ordered cleanup

An ownerless signed lease can retain one operation-local character buffer by
providing two ordered release calls in its `finally`: the declared handle
release followed by a `cint` release taking `asCString` of that same buffer.
Both are explicit `release` imports. The compiler promotes the bounded buffer
to owned storage before acquisition. A `CString` release can only be invoked
as that validated second composite release; unrelated lexical status scopes
cannot introduce a string-based cleanup call. The compiler preserves the buffer
through successful
publication, early return, cancellation, execution-budget failure and refused
resource publication. The handle release always precedes the storage release,
and a failure from the first does not suppress the second. Both releases run
once, and the retained allocation is then freed.

The terminal scalar frame calls `endLeaseWithCleanupStatus(lease)`. Its consumer
provides at least four output bytes. The scalar contains the first signed
cleanup status and the four little-endian bytes contain the second. The runtime
refuses insufficient output capacity before entering any retained-resource
frame, including one compiled with the ordinary `endLease` marker, so the second
status cannot be silently discarded. A nonzero primary frame outcome remains
primary. Expected cleanup failure statuses are preserved independently.

Retained signed frames can consume the two resources deliberately:

- `hasLeaseHandle(lease)` and `hasLeaseStorage(lease)` inspect their lifetimes.
- `closeLeaseHandle(lease)` releases the handle once and returns its raw `cint`
  status. The storage remains owned even when that release reports failure.
- `leaseCString(lease)` borrows the retained name directly as a synchronous
  ordinary C import's `CString` argument. The callee must finish using it before
  returning. It cannot become a local, returned value or retained pointer.
- `removeLeaseStorage(lease)` performs the storage release once after the handle
  is consumed. `commitLeaseStorage(lease)` instead transfers that ownership
  without calling its release, after the caller has confirmed an external commit.
- `endLease(lease)` or `endLeaseWithCleanupStatus(lease)` retires the remaining
  context. It attempts only releases not already consumed, then frees the
  retained allocation. Earlier partial releases are never repeated.

An identifier cannot be borrowed after its handle is consumed. Name borrows
remain valid until their storage is released or committed. Partial release is
refused inside another native resource scope or borrow. Duplicate and incorrectly
ordered operations fail before entering their provider. Checked failure still
retires any remaining resources in their original release order.

Where a C release defines `errno`, capture `readErrno()` immediately after the
partial operation, before another C call or context destruction. Interpret it
only according to that C API's returned status. The caller can thereby preserve
both primary and cleanup diagnostics without a handwritten adapter. Native
terminal status packets retain their existing four-byte second-result layout;
no previously consumed release status is fabricated or reported twice.

### Read-only metadata during handle creation

A local layout can declare a `CString` field and set it with a literal,
for example `version.client.SetString("editor")`. The literal has static
storage duration. A `ConstRef<Version>` field on a second local record can
refer to that metadata during handle acquisition using
`addressWithRecord(options, options.version, version)`. The compiler checks
the field type and offset against the imported declaration. It fills the
pointer only in a temporary copy passed to the call. Both records must be
distinct and stay protected during the acquisition scope. The callee must
consume metadata synchronously. APIs that retain either record require an
independent lifetime contract. Direct reads or assignments of these pointer
fields and overlapping records are rejected. A checked byte start can
also use `SetString(asCString(input))` with the retained input described
above. The record itself still belongs to the synchronous call.

`addressWithRecord` also accepts multiple disjoint field/value pairs, and a
value may be another `addressWithRecord` binding:

```text
addressWithRecord(request,
    request.queues, addressWithRecord(queue, queue.priorities, priority),
    request.features, features)
```

Each field is a direct `ConstRef<T>` field of its supplied local record. A leaf
can be a distinct local record or an owned local scalar of exactly `T`.
Entry parameters, pending outputs, arbitrary expressions, duplicate fields and
reused storage roots are refused. Pointer fields remain null in the original
records. Generated nested record temporaries live through the synchronous C
call expression; the callee may retain none of their addresses. Every referenced
local remains protected from mutation throughout the acquisition scope. The
compiler limits nested bindings to 32 records and includes all temporary record
copies in the existing 16 KiB aggregate record/array allowance.

In a checked dependent start with one parent, use
`addressWithRecord(info, info.words, wordRef(input, info.bytes))` to pass a
ByteView as an aligned, read-only array of native unsigned 32-bit words.
The direct field must be `ConstRef<cuint>`. The byte length must come from
a `cuint` or `culong` field on the same record. It must equal the full input
length and be a nonzero multiple of four. The provider sees one typed copy
through the synchronous acquisition call only. There is no byte swapping.
One such field is permitted per entry. The input cannot also back a retained
string. Owned packets keep their 1 MiB limit. A hosted-owner operation can
accept a borrowed input through 4 MiB. The copy is released on either outcome.

Use `float32 priority = toFloat32(1.0);` for a C `const float*` leaf.
The explicit conversion accepts a binary64 scalar, refuses non-finite values
and values outside the finite binary32 range before external I/O, and rounds
admitted values to binary32. Underflow may produce signed zero. Existing
`float` remains C `double`; header field and function signatures are still
checked exactly. `SetStrings` continues to publish its immutable string table
and matching count on the original local record before the metadata copy.

The workflow-owned `metadata` group under `workflows/native.x11` supplies a
synthetic creation API, runtime checks and refusal controls. Selecting
`PIPELANG_X11_METADATA_BASELINE=1` instead checks the installed pre-capability
compiler's nested-record refusal. This is a Linux x64 synchronous C-ABI
qualification seam; it does not establish Vulkan or interactive engine proof.

### Borrowing a live identifier when creating a separate pair

A direct paired output start may take one `LeaseView<Acquire>` immediately
after `LeaseStart<Create>`. The caller supplies a const frame from a live
owner and identifier lease. Only `addressWithLease` may read this view.
It binds both fields of a temporary record from that same frame for the
synchronous acquisition call. The view cannot end the original lease or
publish the identifier. For a checked operation, the scalar is the source ticket. The
input packet may supply one additional `cint` or a retained `ByteView`. The reply publishes a separate
ticket only on success. A stale ticket, failed start or malformed packet
does not retire the source.

Use this for APIs that consume the record during creation. The view adds
no ownership of the original resource to the new pair. If the external API
requires the source to stay live for subsequent calls, the surrounding
owner must retain it and close the pair first. The independent registry
witness exercises copied inputs, rollback and rejected reentrant close.

### Synchronous record enumeration

For a C function ending in an in/out unsigned count and an optional array
of records, declare the pair as `Ref<cuint> count, Ptr<Row>? rows`. The
result may be a C integer or enum status with zero for success, or
`void` when the count alone determines the written prefix. For a void
fill, first query the required capacity and reject oversized requests.
An API that silently truncates at the supplied capacity cannot indicate
that its inventory has grown between calls. Use
`null` to query the count. For a fill, pass a local
`FixedArray<Row, 2> rows = zeroed();` directly after `addressOf(count)`.
The initial count is the number of rows the provider may write. It must
fit the table. The provider must obey the count and return synchronously
without retaining either address.

Each fill invalidates the previous prefix. A successful call publishes
only the returned prefix, which cannot exceed the requested count.
`rows.At(index)` supplies a read-only row. A nonzero status publishes no
rows, even when the provider filled some of them. Declared fields must
be scalars, individual C enums or fixed scalar arrays. Use `toInt` on a
declared enum member for checked conversion. A value outside the signed
int range rejects the call before publishing outputs. A zeroed local table
and its publication count share the 16 KiB local array budget.

For larger record tables a checked operation can use
`FixedArray<Row, 2048> rows = packetScratch();`. This reserves an aligned,
zero-initialized table from the unpublished tail of the caller's output
packet. Budget for the rows, a four-byte count, structure and alignment
padding, and the fields written to the reply. The packet limit stays at
1 MiB. Reservations last until the synchronous operation returns and
accumulate across repeated declarations. A failed reservation stops the
operation before its fill. No table storage appears in the reply length.

Use `writeCString(rows.At(index).label)` to publish a fixed C character
field as a length followed by bytes. A terminating zero must occur within
the declared field. An unterminated name or insufficient reply space
fails the operation without publishing a partial packet.

### Creating an independent resource from an enumerated handle

A checked start can borrow a paired output lease as a LeaseView and query
a handle table through its Owner. The same view exposes Child to synchronous
queries so a factory can verify that the selected handle supports the live
target. Neither borrowed member can retire the pair or become an independent
factory input. A factory can consume an element of the checked table as its
first argument and write an independent output. Its release
takes the new handle and the matching default context, if any. A release
that also takes the parent describes a paired resource and still requires
the original nested acquisition. A raw entry pointer cannot replace the
checked table element. The table remains local to the active call.

A later start can compare a live lease view with a fresh table element
using `matchesSource(view, handles.At(index))`. The compiler captures the
factory argument once and compares its identity without exposing a raw
pointer. The candidate must have the original opaque handle type.
The caller must keep the source provider live and account for providers
that reuse handles after retirement.

The EndpointStart fixture demonstrates the lifetime rule. The new owner
publishes only after successful acquisition. A failed status leaves its
output indeterminate. A later failure releases a successfully acquired
handle once. Neither failure consumes the source ticket. The caller owns
the order of shutdown when the provider requires the source to stay live.

A checked start taking a LeaseView followed by a CStringTable may insert
one to three cint arguments immediately before the table. Encode them in
declaration order as consecutive native integers with no padding. The
remaining bytes must form a valid nonempty NUL-terminated string table.
The complete packet still fits in 1 MiB and the table admits at most 4096
strings. Only the table bytes are retained with the new resource.
