# PipeLang.Networking

Select the checksum-pinned `PipeLang.Networking` SDK source library and import
`PipeLang.Networking` in an ordinary direct-native application. The `Tcp`
operations `Connect`, `Accept`, `Read`, and `Write` wait synchronously
and can run in bounded `parallel foreach` workers. Use them outside async,
lock and `finally` bodies, including through helper calls. Directly await
`ConnectAsync(address, port, deadline, token)`,
`AcceptAsync(listener, deadline, token)`,
`ReadAsync(connection, maximumBytes, deadline, token)` or
`WriteAsync(connection, bytes, offset, count, deadline, token)` from an async
method. These return
the same `TcpResult` on the source owner thread after the SDK worker
finishes the bounded wait. The SDK
implements IPv4 TCP on Linux, macOS and Windows. Other native hosts
return `Unsupported`. The dedicated full TCP suite targets Linux x64.
The package workflow also builds the async loopback consumer using the
relocated SDK on Linux, Windows and macOS, on x64 and ARM64. It checks
partial transfers, deadlines, cancellation, socket handoff, EOF, cleanup
and rebinding after the client closes first. These checks run independently
of TLS. A host is qualified only by a successful native package run.

## Endpoints, deadlines and I/O

```pipelang
var deadline = Tcp.DeadlineAfter(1000);
var listener = Tcp.Listen(2130706433, 0, deadline.deadline, CancellationToken.None);
```

IPv4 addresses are integers in network notation. For example, `127.0.0.1`
is `2130706433`. Bind accepts a caller-selected address and a port from 0 to
65535. Port 0 requests an ephemeral port. A successful `Listen` returns the
bound address and actual port. Connect requires an explicit IPv4 address and
port from 1 to 65535. `Accept` returns one connected handle and its peer
address and port. Each listener admits an OS connection queue with a requested
backlog of 16. Applications own their endpoint selection policy.
Linux listeners set `SO_REUSEADDR` before binding so an application can restart
after closing an accepted connection. A second live listener on that endpoint
still fails.

`DeadlineAfter(milliseconds)` accepts 1 through 86,400,000 and returns an
absolute steady clock deadline in milliseconds. Pass that same value through
`Listen(address, port, deadline, token)`, `Connect(address, port, deadline,
token)`, `Accept(listener, deadline, token)`, and subsequent I/O to spend one
budget across the sequence. The deadline has meaning only on the same host
clock. A wait polls for readiness and rechecks the deadline and cancellation
at most every 20 ms of scheduled time. The clock is independent of wall-clock
adjustments.

- `Read(connection, maximumBytes, deadline, token)` returns the available
  bytes and the actual count. It may return fewer bytes than requested.
  The runtime admits result storage before consuming available bytes. An
  invocation byte-storage failure leaves those bytes queued.
  An orderly peer shutdown returns `EndOfStream` with zero bytes after
  any queued bytes have been read.
- `Write(connection, bytes, offset, count, deadline, token)` returns the
  number accepted by the kernel. The caller advances its offset by that count
  and resubmits the remainder. A successful write does not confirm peer receipt.
- Read and write require 1 through 1,048,576 requested bytes, obey the existing
  `ByteBuffer` size limit, and transfer at most 65,536 bytes per call. Each
  write range must fit in the supplied buffer. A full send queue waits for
  readiness within the same deadline. Zero-progress failures carry a zero
  count. `PeerReset`, `ConnectionRefused`, `TimedOut`, `Cancelled`, validation
  failures and unexpected system errors have distinct outcomes.

An awaited read reserves up to 65,536 bytes of the requested capacity before
the worker runs. Budget exhaustion therefore leaves data queued. Only the
bytes actually read appear in the result. An awaited write takes a snapshot
of the buffer before suspension. A completed transfer reports its count
even when cancellation races with delivery of the result. Advance the offset
by that count before deciding whether to continue.

## Ownership and cancellation

The invocation reserves a slot before opening or accepting a socket. The 128
slots cover both open handles and pending acquisitions. A full table returns
`Failed` with `EMFILE` before the network operation. A handle is an opaque ticket,
valid for the lifetime of its open socket in the creating invocation. Workers
in a `parallel foreach` share that invocation's socket table and join before
the parent proceeds. Use one operation per handle at a time. A competing
operation or close returns `Busy`. The listener and accepted connection have
independent handles and lifetimes. `OpenCount()` reports the invocation's
currently registered handles.

Cancellation can come from the supplied token or from the owning invocation.
A cooperating worker can call `CancelPending(handle)` to cancel a readiness
wait on an existing socket. It returns `Idle` when there is no such wait.
The cancelled I/O returns `Cancelled` with zero progress. A failed accept
leaves the listener available for another call. After an I/O failure, the
caller still owns the connection and controls when to close it.

When a parallel item fails, blocked TCP calls in sibling items unwind as
cancellation and run their cleanup. The parallel operation reports the first
recorded item failure in source order. Explicit token or `CancelPending`
cancellation normally returns the TCP `Cancelled` outcome.

Use `Tcp.Close(handle)` in `finally` after successful acquisition. Close
releases ownership and does not wait for the peer. A stale ticket cannot
reopen or close another resource. The invocation closes any surviving
descriptors at teardown. The result keeps the primary outcome and
`systemError` separate from `cleanupError`. Even when Linux reports a close
error, the socket ticket is invalidated and close is never retried.

The stream contract uses the existing bounded bytes and explicit ownership.
[#85](https://github.com/Dockpipe-Industries/pipelang/issues/85) owns the
shared streaming lifecycle and long-stream consumers.
[#91](https://github.com/Dockpipe-Industries/pipelang/issues/91) owns checked
source disposal and escaping-borrow rules. The current API serializes work
per handle. The exclusive [TLS handoff](https://github.com/Dockpipe-Industries/pipelang/issues/158)
carries the acquisition deadline forward and invalidates the old TCP ticket
on successful transfer. The SDK publishes no raw descriptor to PipeLang.

## Installed qualification

Run `workflows/test/tcp.config.yml` with the repository's pinned
`DOCKPIPE_BIN` and the following environment.

| Variable | Input |
| --- | --- |
| `PIPELANG_TCP_PROOF` | A fresh absolute output path outside the checkout |
| `PIPELANG_TCP_SDK` | The installed SDK prefix |
| `PIPELANG_TCP_SDK_SHA256` | The installed SDK manifest SHA-256 |
| `PIPELANG_TCP_RUNNER` | The independently qualified `pipelang-contained` executable |
| `PIPELANG_TCP_RUNNER_SHA256` | The runner SHA-256 |
| `PIPELANG_TCP_LLC` | The absolute LLVM `llc` executable |
| `PIPELANG_TCP_CXX` | The absolute C++ compiler used for the SDK |

```sh
"$DOCKPIPE_BIN" --workflow-file workflows/test/tcp.config.yml
```

The workflow verifies and relocates the installed SDK, stages a pinned link
SDK, and builds the standalone peer fixture twice, in debug and release mode.
Both peers and their assertions are PipeLang source. They verify that a
failed parallel item interrupts a silent sibling read and preserves the
primary error. A separate compiler
check rejects a recursive call chain that would exceed the stack limit with
TCP scratch included.

The native companion checks actual Linux descriptor counts, peer reset,
backpressure, an explicit in-flight caller token, invocation teardown,
socket capacity before network syscalls, and preservation of queued bytes at
both byte-storage limits. It also verifies that an injected close failure
preserves the primary bind failure. The companion runs in normal and
ASan/UBSan modes.
