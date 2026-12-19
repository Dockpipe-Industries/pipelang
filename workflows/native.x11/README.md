# Linux x64 X11 imports, synchronous borrows and owner-thread leases

The fixture compiles one authored PipeLang object that imports
`XGrabPointer`, `XUngrabPointer`, `XGetEventData` and `XFreeEventData` directly.
It checks the system C declarations and layouts for the opaque display,
mutable event cookie, and raw XI2 payload. It exercises the same sequence as
the ForgePipe #29 witness, with pointer capture and release around the cookie.
[PipeLang #32](https://github.com/Dockpipe-Industries/pipelang/issues/32) ·
[PipeLang #33](https://github.com/Dockpipe-Industries/pipelang/issues/33) ·
[PipeLang #34](https://github.com/Dockpipe-Industries/pipelang/issues/34) ·
[ForgePipe #29](https://github.com/Dockpipe-Industries/forgepipe/issues/29)

The installed SDK compiles debug and release objects. Each object links with
Xlib test doubles that compare the exact call sequence on success, denied grab,
failed cookie acquisition, cancellation before or after acquisition and after
reading, invalid storage, malformed views, and an injected ungrab error. The
sparse mask spans two bytes and omits X, so Y must use the first compact value.
Only copied motion leaves the lifetime scope. The release object also links
against system libX11 in a separate headless smoke check.

The compiler controls reject layout, signature and argument mismatches, a
wrong release, writes and escapes, a stale owner or view, suspension, and
foreign calls during a borrow. Runtime controls check negative and one-past-end
view indices, wrong-thread entry, null storage and overlapping mutable input
records. Any acquired resources are released before a bounds failure returns.
The fixture uses local Xlib doubles for event delivery and cancellation. The
zero ungrab return is injected to exercise checked status propagation. Real
`XUngrabPointer` sends an X11 request and its integer return carries no server
acknowledgement. `XFreeEventData` returns void.
[Xlib pointer control](https://www.x.org/releases/X11R7.6/doc/libX11/specs/libX11/libX11.html) ·
[Xlib generic event cookies](https://www.x.org/Development/Documentation/XGE/)

The lease fixture calls separate PipeLang start and frame entries. One grab
survives 65,536 bounded frame calls before a simulated focus-loss event.
Every frame still frees its cookie and copies out only motion values. The
fixture checks Escape, window and owner shutdown, cancellation, abandonment,
stale and wrong-thread tokens, and repeated close attempts. It also forces
start and frame budget exhaustion, injects failure before lease publication,
and checks that a failed release does not replace the terminal frame outcome.
Both compiler profiles run these checks against the same pinned SDK.
The shared-release fixture keeps one slot leased while a frame independently
acquires and releases another slot through the same release function. It
rejects a mismatched or overlapping key before acquisition and checks Boolean
and floating-point cleanup literals against the C signature.

Run on Linux x64 with an installed NativeObject SDK, C++20, development headers
for Xlib and XI2, and GNU-compatible linker wrapping. Set the SDK digest from
the producer receipt and run the exact DockPipe binary admitted by the
repository lock. The workflow verifies the installed inventory and runs the
proof within the existing containment limits.

The workflow runs the legacy interop, ownership, signed handle, retained storage and atomic
lifetime groups in separate contained jobs. Each keeps the
180-second job and 150-second unit limit. The legacy group creates the fresh proof root first and retains its
original proof paths. The additional groups use `ownership/`, `filehandle/`, `retained/` and `atomic/` below that proof root. Every group is mandatory.

```sh
proof=$(mktemp -d)
PIPELANG_X11_SDK=/absolute/path/to/sdk \
PIPELANG_X11_SDK_SHA256="$sdk_manifest_sha256" \
PIPELANG_X11_LINK_SDK=/absolute/path/to/link-sdk \
PIPELANG_X11_LINK_SHA256="$link_manifest_sha256" \
PIPELANG_X11_LLC=/absolute/path/to/llc \
PIPELANG_X11_PROOF="$proof/x11" \
"$DOCKPIPE_BIN" --workflow-file workflows/native.x11/config.yml
```

Live event delivery, focus handling and pointer capture in the consumer are
tracked by ForgePipe #30.
[ForgePipe #30](https://github.com/Dockpipe-Industries/forgepipe/issues/30)

The `job` group qualifies generated queued jobs and the caller-supplied executor
contract in its own unchanged 180-second job / 150-second unit. All groups run by
default. For a focused local proof, select `PIPELANG_X11_CASE=job` with the same
exact installed SDK, link SDK and LLVM inputs used by the other groups.

The `jobbytes` group separately qualifies exact unsigned limbs and owned byte
sequence results, including a complete 16 MiB snapshot and cumulative publication
bounds. Select it with `PIPELANG_X11_CASE=jobbytes`; default execution includes it
with the same containment deadlines as the other groups.

The `callbacks` group qualifies transferred cancellation callbacks and captured
native exception ownership through independent hosted receiver owners. It also
runs a separately labelled internal arena unit and precise negative controls.
Select it with `PIPELANG_X11_CASE=callbacks`; default qualification includes it.
Each group retains its existing 180-second job and 150-second unit containment.

The `records` group also qualifies read-only fixed C record fields using
`FixedRecordFields.pipe`. A declaration such as `MemoryRow memoryTypes[32] = 4;`
requires exact C array type, extent, parent and row size/alignment, and field
offsets. Rows may expose scalar and enum fields only; pointer fields and nested
arrays are refused. `properties.memoryTypes.At(index).propertyFlags` reads a
scalar through a checked const view. Both index endpoints and invalid negative
and past-end indices are tested in debug and release, preserving output values
on failure. Row mutation, address aliases, escaping rows, unsigned indices and
incorrect C array extents are rejected. Existing scalar-array limits remain.

A status lease on a borrowed connection may follow its matching cint release
with one ordinary call on that same owner in finally. Use this for notifications
such as XFlush whose return value carries no required diagnostic. The call
takes only the owner and returns void or cint. Its result is discarded.
Retirement preserves the release status even on rollback and budget exhaustion.
The capture fixture checks ordering independently of lexical pointer sampling.

SingleFence tests several empty array arguments in a synchronous C call.
Each optional scalar or record ConstRef requires its own preceding cint or
cuint count. Pass 0 or toCUInt(0) immediately before null. Other arguments
may follow, including a required record. Variable counts and non-null array
arguments remain outside this form.
