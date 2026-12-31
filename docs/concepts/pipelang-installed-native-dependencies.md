# Installed native dependencies

An ordinary direct-native executable or a Linux hosted receiver
can call a pinned static native provider with `Native.Call`. Import the installed `PipeLang.Native` source
library through a checksum-pinned source library reference. The signature is
`Native.Call(string operation, NativePacket request, int maximumBytes, CancellationToken token)`
and the return type is `Result<NativePacket,NativeError>`. The operation
must be a literal identifier. Use a normal effectful method or test. Calls run
on the same thread, including when called from an async method. The compiler
rejects the operation in constructors, pure methods, parallel helpers and
backends without the native application runtime.

The request and successful response records contain a signed 64-bit scalar and bytes,
including NUL and non-UTF-8 input. The native provider gets a read-only
call-scoped borrow of the input and writable call-scoped output storage capped
by `maximumBytes` (0 through 1 MiB). It reports the initialized output length.
PipeLang checks that length before copying the reply into owned byte storage.
On failure or cancellation the provider reports a nonnegative error code and
zero output bytes. A `NativeError.code` of `-1` means a rejected boundary value, such as an
invalid capacity, result tag, or output length, or a wrong-thread poll.
A cancellation code of `-2` means the runtime observed cancellation before invoking the
provider or before publishing a successful result. On either failure or
cancellation, `NativeError.enteredProvider` reports whether the call reached
the provider. When it is true, the provider may have made external changes.
Retry requires reconciliation or an idempotency guarantee from that provider.

The provider uses the installed `pipelang/native/dependency_v1.h` header and
`PIPELANG_DEFINE_DEPENDENCY_V1(operation)` to define each operation. That macro
supplies the prototype and its companion signature symbol. The provider checks
the request and reply structure sizes, reads at most the given input length,
writes at most the output capacity and initializes every byte it reports.
Input, output and cancellation context expire at return. Providers copy
anything they need to retain and own their own cleanup. The cancellation poll
uses one opaque argument and is valid on the calling thread during the
invocation. Polls from a foreign thread return a stop signal and cause the
boundary to reject the reply. Cancellation is cooperative, and a provider
that may block needs a bounded wait and a way to poll again. Providers must
return after releasing resources and must never unwind across the C ABI.

## Bind a provider to a hosted receiver

For a receiver compiled with `pipelang-objectc --host-symbol`, supply the
same absolute `--native-dependencies` manifest and
`--native-dependencies-sha256` digest as for an executable. Pass an absolute
`--linker` path to a compatible ELF linker. Include the installed
`PipeLang.Native` library in the source library references.

The compiler performs a relocatable link with the checked archives, checks
the target and ABI markers, and verifies the original inputs again before
publishing the object. Link the resulting object to the matching installed
native application runtime and any required system libraries. Supply each
provider once. A final shared library requires position-independent provider
code.

Use an exclusive receiver with `Native.Call` or an explicitly declared
`Native.CallNonblocking` operation. A hosted operation
cannot opt into `--host-multiple-tasks` or use `Native.CallAsync`. The owner
should close its resources before releasing a receiver. Tickets remain
local to that binding across method calls. A different binding cannot
borrow them. If a source segment faults before committing its receiver
changes, the runtime discards tickets opened in that segment. A typed
failure returned by the method follows ordinary receiver commit rules.

Dropping a receiver on its owning thread releases its live tickets.
Dropping it elsewhere defers disposal until an owner-thread hosted call
or owner thread exit. Keep the provider code loaded through disposal.
Handle failure and cancellation after entry as possible external changes. Receiver
rollback cannot undo an already performed operation such as consuming an
event or closing a device.

## Portable runtime checks

From a source checkout, select an absolute C++ compiler and a new scratch
directory. The test compiles and runs the socket handoff, file replacement,
range and lease, and child process fixtures. These checks use no provider
account.

```bash
PIPELANG_PLATFORM_CXX=/usr/bin/c++ \
PIPELANG_PLATFORM_PROOF="$(mktemp -d)/runtime" \
"$DOCKPIPE_BIN" --workflow-file workflows/native.debug/platform.yml
```

For Windows, set `PIPELANG_PLATFORM_CXX` to the absolute LLVM-MinGW C++ compiler
path and set `PIPELANG_PLATFORM_MODE=--build-only` on the same invocation.
Run `tcp.exe`, `files.exe`, `range.exe`, `platform.exe` and `process.exe` in a fresh
directory on Windows with `INHERIT_TEST=parent`. The managed child must
receive only the environment its caller supplies. Also run the storage
package's receipt test against the pinned file provider before qualifying
a new platform for uploads.

## Install and select a provider

Install a manifest beside GNU-format static archives. List each operation once.
Use an empty `operations` array for link-only dependencies such as a pinned
cryptographic provider. The manifest must declare at least one operation.
Paths name sibling files. All archives use the same target and participate in
one linker group.

On Linux the same archive manifest works with an explicitly selected
[shared application runtime](pipelang-direct-native.md#linux-shared-runtime-executables).
Stage that link SDK with `--native-dependencies` and add `--linux-shared-runtime`
to the build. Provider code still comes from the hashed static archives.
The executable uses the adjacent versioned PipeLang runtime and compatible
host system libraries. The runtime exposes the three ticket operations from
`dependency_resource_v1.h` to the linked provider. Runtime selection does
not change the archive limits, manifest checks or required ABI markers.

```json
{
  "abi": "pipelang.native-dependency.v1",
  "target": "linux-x64",
  "archives": [
    {
      "path": "libprovider.a",
      "sha256": "<64 lowercase hex digits>",
      "operations": ["example"]
    },
    {
      "path": "libsupport.a",
      "sha256": "<64 lowercase hex digits>",
      "operations": []
    }
  ]
}
```

```sh
"$PIPELANG/bin/pipelang" build \
    --project-root "$APP" --project-entry Entry.pipe --source-libraries "$REFERENCES" \
    --entry Example.Entry.Run --target linux-x64 \
    --llc "$LLC" --linker "$LD" \
    --link-sdk "$LINK_SDK" --link-sdk-sha256 "$LINK_SDK_SHA256" \
    --native-dependencies "$PROVIDER/native.json" \
    --native-dependencies-sha256 "$PROVIDER_MANIFEST_SHA256" \
    --output "$APP/example"
```

The manifest pin is a consumer input. The compiler checks the ABI profile,
target, operation declarations, archive digests and each member's object format
and architecture. Linux uses ELF, LLVM-MinGW uses COFF, and Darwin uses
Mach-O with a BSD archive index. A native provider must be built for the exact
application target.
The admitted archive index must place each declared C entry and its versioned
signature symbol in the same member of the named archive. Archives may not
export undeclared operations or ABI signature symbols. The
linker consumes private snapshots of the verified archive bytes, and the
compiler checks each linked ABI marker. ELF includes symbol sizes and must
describe a one-byte object. COFF and Mach-O use a private linker map to
locate the marker in a data section of the final executable. The compiler
requires the expected marker byte before publication on every platform. It re-verifies the install before publishing an executable. Static
archives contribute executable code to the application. These checks establish
identity and ABI selection at a trusted provider boundary. The provider owns
the safety of its machine code and its handling of borrowed memory.

Provider archives must use the public dependency ABI. The compiler checks
each object in the archive, including support objects with no declared
operations, for references to or definitions of private `pipelang_native_`
symbols. Use the resource functions in `dependency_resource_v1.h` for
runtime-managed handles. This check does not infer operating system access
from arbitrary machine code. Declare required capabilities for each operation.

For a hosted source-library consumer, the compiler verifies the requested
host entry and checks external references in the generated receiver before
publishing it or linking provider archives. The host still owns the final
application link.

The existing [checked synchronous C object profile](pipelang-c-interop.md)
continues to support its distinct `extern C` grammar and resource scopes.

## Application diagnostics

The installed Linux application provider (`native-application/platform.json`)
exports `write_stderr` for diagnostic output. Supply 1 to 1,048,576 bytes,
including any line ending. Cancellation and failure can leave partial output,
as with `write_stdout`. The transfer provider built by `stage-transfer.sh`
does not export `write_stderr`.

## Platform operations for transfer workers

The [transfer staging script](../../workflows/tls.stream/assets/scripts/stage-transfer.sh)
builds the platform archive for the selected target. Pin the generated
`provider/transfer-native.json` alongside its archives. Static Linux applications use the SDK process supervisor to call the host's
`/usr/bin/getent ahostsv4`. This keeps dynamic name-service modules in
the host libc process. A missing helper fails the lookup.

| Operation | Inputs and result |
| --- | --- |
| `write_stdout` | Write and flush 1 to 1,048,576 bytes to the process output. Supply the line ending when needed. Treat failure as a potentially partial write. |
| `host_target` | Return the supported native target as UTF-8. Unsupported hosts fail. |
| `archive_program` | Return the absolute system tar path. The caller selects arguments and verifies the archive. |
| `physical_directory` | Create missing directories. Scalar 1 requires a new final directory under an existing parent. |
| `physical_stat` | Return file size, -1 for a missing leaf or -2 for a directory. Reject links and special files. |
| `copy_exclusive` | Copy a regular file into a new path within the scalar byte limit. |
| `rename_exclusive` | Move a file or directory without replacing an existing destination. |
| `same_tree` | Require identical names, entry types and file bytes, up to 8,192 entries per tree. |
| `scratch_tree` | Supply an existing parent. Receive a private directory path and an invocation-owned ticket. |
| `release_tree` | Remove the scratch directory using the ticket. The runtime also retires abandoned tickets. |
| `executable_target` | Check the host executable header and architecture, plus execute access on Unix. Verify trusted digests separately. |
| `unlink_regular` | Remove one regular file. |
| `create_output` | Create an exclusive regular file at an absolute path. Returns an invocation-owned ticket. |
| `write_output` | Supply the ticket and up to 1 MiB of bytes. Discard partial output after failure or cancellation. |
| `finish_output` | Flush and retire the ticket. Verify the file before moving it into the cache. |
| `resolve_ipv4` | Supply a hostname of 1–253 bytes and a timeout of 1–30,000 ms. Returns the first IPv4 address in host byte order. |
| `wait_milliseconds` | Supply a delay from zero through 60,000 ms. Cancellation interrupts the wait. |
| `current_executable` | Returns the canonical executable path as UTF-8 with forward slashes. |
| `system_root` | Returns the Windows system directory root for an isolated child environment. Other systems return an empty buffer. |
| `temporary_directory` | Creates a private directory and returns its UTF-8 path and an invocation-owned ticket. |
| `release_directory` | Supply the ticket after reaping the children. Removes regular files and the directory. Links and subdirectories prevent cleanup. |

A timed-out resolver call can continue inside the operating system. It retains
only copied query data and occupies one of 16 lookup slots until it finishes.
The HTTP client must still authenticate the original hostname through TLS.
Only the caller selects which environment entries to forward to children.

Use absolute UTF-8 physical paths with forward slashes for the filesystem
operations. Separate the two paths of `copy_exclusive`, `rename_exclusive`
and `same_tree` with a single LF. Keep staging directories private to the
invocation. Path checks cannot prevent a concurrent writer from changing a
directory between checks.

## Qualification

See the [installed TLS handoff](../../workflows/tls.stream/README.md) for
provider selection, verified inputs, relocation and execution evidence.

On Linux x64 and ARM64, run `$DOCKPIPE_BIN --workflow-file workflows/tls.stream/installed.yml`
with an installed SDK under `PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk`. Set
`RUNNER_TEMP` to the absolute path of a fresh directory outside the checkout.
The OpenSSL handoff and the x64 native debug workflow both run the installed
binding verifier. It builds a
fixture provider against the installed ABI header, then builds and runs
source-only executables using the installed CLI. It checks binary and scalar
round trips, reply ownership, typed failure, malformed lengths, foreign-thread
poll rejection, reply ownership across async suspension, and cancellation
after entry followed by cleanup and a new call. On Linux the launcher can
cancel an explicit body token when an inherited descriptor becomes readable
(`--cancel-body-on-readable-fd=FD`). The fixture writes its readiness byte
from inside the provider and requires the provider's cancellation result. The unit also checks that invalid dependency inputs leave the
last successful executable intact and records SHA-256 pins in
`installed-binding/inputs.sha256`.

[PipeServe #18](https://github.com/Dockpipe-Industries/pipeserve/pull/18) has an
installed source port and an existing native client adapter. Its ordinary
direct-native test still needs a provider built against this ABI and an owned
mapping between the byte-and-scalar packet and `IHttpClient.Send`'s typed
request and response. A real loopback 404, authenticated mTLS and cancellation
during a stalled transfer are the integration gate. A source-only loopback peer
depends on [bounded TCP](https://github.com/Dockpipe-Industries/pipelang/issues/157)
and [verified TLS](https://github.com/Dockpipe-Industries/pipelang/issues/158).
The shared transport deadline, endpoint and certificate policy, and streaming
over the scalar byte ceiling belong to those SDK and PipeServe contracts.

`Native.Call` can block and is only admitted outside async, lock and finally
call closures. Use `Native.CallNonblocking` for operations guaranteed to return
without waiting. The checksum-pinned manifest must list every such operation in
`nonblocking_operations`. This declaration is a contract of the trusted native
provider. Both call forms still honor invocation cancellation.

Use `Native.CallCleanup("release", packet, 0, CancellationToken.None)`
for a synchronous, terminal operation on a resource ticket. Put its literal
operation name in the checksum-pinned manifest's `cleanup_operations` array.
Each entry must be declared by one of the archives. Duplicate entries and
overlap with `nonblocking_operations` are rejected. Ordinary blocking calls
remain prohibited through finally, lock and async call chains.

A cleanup call may run in a synchronous finally block or a synchronous helper.
Its callers must stay outside async methods and locks. Cleanup can block
during release. The provider is responsible for bounded shutdown and must
retire the borrowed ticket before reporting success. The runtime passes no
cancellation signal to this one operation, even when task cancellation
triggered unwinding. Paired retirement can request exactly four bytes for
the second signed release status. Use zero bytes otherwise. A successful
reply must match this size exactly. Neither form may publish a new ticket.
A provider reporting success without retiring its borrow produces a failure.
Cleanup does not change the outcome chosen by the source method unless the
source explicitly raises a cleanup fault.

Ordinary direct-native applications can also directly await
`Native.CallAsync`. The runtime copies the bounded request before queuing the
operation on the task scope's host worker. The provider uses the same C ABI.
The worker holds any newly published resource until the owner thread packs the
reply. Source continuations and source-owned values stay on the owner thread.
A provider used across sync and async calls must allow its resources to move
between operation threads. Each individual call and its request views remain
confined to the thread invoking it. Use an absolute deadline and check the
cancellation callback during provider waits. The task scope serves jobs in
FIFO order and uses one worker, so operations that require another peer to
make progress should use independent scopes.

Async methods in ordinary native projects can return `Task<Result<T,E>>`
with an owned record or enum error. Authored failures and cancellations retain
their typed payload. Unexpected execution faults reach source error handling.
The executable launcher and outbound async host-service contracts keep their
existing string error boundary.
