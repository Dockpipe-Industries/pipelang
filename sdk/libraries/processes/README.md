# PipeLang.Processes

The installed source library supplies the result types for the direct native
backend. Select its checksum-pinned `library.json` in the project's source
library references and import `PipeLang.Processes`.

```pipelang
var arguments = Array<string>.Create(2, "");
arguments.Set(0, "--version");
arguments.Set(1, "argument with spaces");
ProcessResult result = Process.Run(executable, arguments, workingDirectory, 5000, 65536, 65536, token);
```

`Process.Run` takes an absolute executable path, an ordered argument array, an
absolute working directory, a timeout in milliseconds, independent stdout and
stderr byte limits, and a `CancellationToken`. The invocation is a blocking
effect. It can be called from a native entry or a regular effectful method.
Cancellation may come from the caller's token or the owning invocation. Use
`CancellationToken.None` when no additional token is needed.

### Declaring child services

When a tool uses services on behalf of the caller, append a nonempty
array of literal capability names after the cancellation token. Both
`Process.Run` and `Process.Start` accept this compile-time declaration.

```pipelang
var response = Process.Run(program, arguments, directory, 16000, 1048576, 64,
    token, ["network", "filesystem"]);
```

The caller needs `process` plus every listed service. The compiler
propagates those requirements to calling package operations. Unknown names,
duplicates, empty lists and computed names are errors. The array is omitted
from the runtime call. Existing calls without a list continue to require
`process` and any effects of their argument expressions.

The compiler cannot inspect arbitrary child programs. Declare the services
of the selected operation, including services delegated through a launcher.
The declaration does not sandbox the child or grant it operating system
permissions. Use an explicit target policy to enforce the service set.

Linux x64 and ARM64 with glibc 2.34 or later, macOS and Windows provide native process execution.
Other native targets return `Unsupported`. The generated C++ backend rejects
the operation. Executable selection uses the supplied path directly, including
normal OS symlink and executable-format handling. The child inherits the
parent's environment, including `PATH` for tools it launches. The SDK performs
no PATH lookup or shell expansion. It supplies the executable path as
`argv[0]`. Empty strings, whitespace and shell metacharacters are passed
literally. Paths or arguments containing a NUL are invalid. The SDK admits at
most 1,024 arguments and 1 MiB of argument storage. Platform limits may refuse
smaller requests. Standard input comes from `/dev/null`, and descriptors above
standard error are closed before execution.

`Exited` provides the actual `exitCode`, including nonzero tool failures.
`Signalled` provides the terminating `signal`. `LaunchFailed` reports an OS
error in `systemError` for pipe creation, working-directory setup or execution.
`TimedOut`, `Cancelled`, `InvalidRequest`, `Failed` and `Unsupported` are
separate outcomes. `Failed` denotes an error while observing or collecting
from the child. Fields specific to another outcome should be ignored.
`cleanupError` separately reports an OS cleanup error when nonzero. For
example, a compiler check can require a clean `Exited` result, a nonzero exit
code, and the expected bytes in stderr.

The timeout range is 1 ms to 24 hours. Each stream independently admits
0 bytes to 1 MiB and retains the first bytes within its limit. A zero limit
still drains the stream, with the truncation flag set if any bytes are
discarded. Captures are `ByteBuffer` values, including binary output. Decode
only known UTF-8 diagnostics. Truncation may split a UTF-8 sequence.

Each call owns its direct child, streams and wait.

On Windows each blocking launch owns a separate kill-on-close job. On exit,
timeout or cancellation, the SDK terminates the job, waits up to 250 ms for
the leader and drains queued output on successful cleanup. A cleanup failure
is reported in `cleanupError`. Closing the job ends ownership. Windows has
no deferred reaper or fixed blocking-call quota. OS resource limits apply.

On POSIX, once the child finishes,
or the timeout or cancellation is observed, the SDK sends SIGKILL to the
private process group and the direct child where applicable, then reaps the
direct child. The call drains bytes already queued and closes both pipes even
if a descendant holds a writer. Descendants that leave the process group may
outlive the invocation. The SDK does not act as their reaper or as a sandbox.
The host must leave its child wait status available. A concurrent catch-all
reaper or ignored SIGCHLD is incompatible with that ownership contract.
The deadline covers monitoring and starts immediately before the launch
request. Kernel launch itself is synchronous. Cleanup allows up to 250 ms
to reap the child in the calling invocation. If the OS refuses to signal the
child or it remains waitable only later, the SDK closes both pipes, reports
`cleanupError` and retains wait ownership in a background reaper. The child
may continue running until it exits or the OS completes termination. The SDK
reserves one of 128 wait slots per active or deferred child. When all slots
are occupied, launch fails with `EAGAIN`.

The 128 POSIX wait slots for blocking calls are independent of managed child admission.

## Managed children

These direct native targets also provide three blocking effects for
managing a child while it is live.

```pipelang
var started = Process.Start(executable, arguments, directory,
                            ["SERVICE_ROLE=runtime"], 4096, token);
if (started.outcome != ManagedProcessOutcome.Started)
    return ReportStartupFailure(started);

var ready = started;
var stopped = started;
try {
    ready = Process.ReadReady(started.handle, 4096, 12000, token);
    // Exercise the service here after checking for Ready.
} finally {
    stopped = Process.Stop(started.handle, 8000, 5000);
}
return ReportResults(ready, stopped);
```

- `Start(executable, arguments, workingDirectory, environment, stderrLimit,
  cancellation)` uses the same path, argument, and descriptor rules as
  `Process.Run`. Its `Array<string>` environment contains literal `NAME=value`
  entries and replaces the inherited environment. Use an empty array for an
  empty environment. Empty names, missing separators, duplicate names, and NULs
  are invalid. At most 1,024 entries and 1 MiB of environment storage are
  admitted. The OS may enforce a lower total. On POSIX, managed launches share 32
  process-wide wait slots across frames, including deferred children. When the
  managed quota is full, `Start` returns `LaunchFailed` with `EAGAIN`.
- `ReadReady(handle, maximumBytes, timeoutMilliseconds, cancellation)` reads
  the first LF-terminated stdout line, including when writes split the line.
  The byte cap includes LF. The returned `ByteBuffer` excludes LF and preserves
  every preceding byte. The timeout range is 1 ms to 24 hours and the cap is
  1 byte to 1 MiB. A valid read attempt consumes the readiness operation for that
  handle. Outcomes include `Ready`, `Exited`, `Signalled`, `TimedOut`,
  `OutputLimit`, and `Cancelled`. A complete line already queued when child
  exit is observed yields `Ready`. That outcome confirms the line was received.
  Verify the service independently before relying on it. Each attempt returns
  the bounded stderr prefix observed so far. Start the readiness read promptly
  to free pipe capacity. The runtime drains both streams in the background after
  the attempt and keeps only the configured stderr prefix.
- `Stop(handle, graceMilliseconds, reapMilliseconds)` returns the bounded
  stderr prefix and normally consumes the handle. Starting cleanup ends the
  readiness operation. On POSIX a nonzero grace sends SIGTERM to the group, then starts
  the configured window for all group members to exit.
  When the grace expires, the runtime sends SIGKILL to the remaining group and
  direct child and waits up to the reap limit. Zero grace starts with SIGKILL.
  Both periods are capped at 24 hours, and the reap limit must be positive.
  Cleanup runs without cancellation. `cleanupError` reports a signal, wait,
  or pipe error separately from the readiness result. If SIGKILL is refused,
  `Stop` returns `Failed` with the signal error in `cleanupError`. The frame
  retains the handle and can retry `Stop`. Frame teardown also attempts
  termination again. `ReapDeferred` means the reaper owns the unfinished wait
  and the handle has been consumed. The first cleanup error is still reported,
  and exit status is available only after a completed wait. If diagnostic
  storage is unavailable, `Stop` still returns its cleanup outcome and
  errors, with empty stderr and `stderrTruncated` set.

Every started handle belongs to the native frame that launched it. Synchronous
helpers in that frame can use it. A different invocation rejects the handle.
A `Stopped` or `ReapDeferred` outcome invalidates it. Call `Stop` in `finally` and keep its
result alongside the primary outcome. A frame that unwinds with outstanding handles
closes their streams. On POSIX it attempts SIGKILL. If signaling is refused during
teardown, the shared reaper retries SIGKILL for up to one second. After that
window, it gives up group signaling permanently and waits only for the direct
child to exit. An exited child is then reaped and releases the slot even if
signaling was refused. The reaper issues no further group signals after giving
up the leader's PID. Descendants may outlive the managed child if the OS
continues to refuse termination or if they leave the process group.

On Windows, the SDK assigns the suspended child to a kill-on-close job
before resuming it. Use absolute drive paths and a command line shorter than
32,767 UTF-16 code units. Environment names compare case-insensitively.
Windows drains both pipes after readiness, even after the leader exits.
Stop allows the entire job to exit during grace, then terminates remaining
members and waits for the leader within the reap limit. A failed cleanup
retains the handle for retry. Frame teardown closes the job.
Console-free Windows children receive no POSIX termination signal.
The Windows implementation limits a frame to 64 live children. Other
direct native platforms report `Unsupported` for the managed operations.

The independent Linux proof uses two fixture services and a small native HTTP
request fixture. The DockPipe MCP acceptance migration depends on the
[installed external binding](https://github.com/Dockpipe-Industries/pipelang/issues/155)
and the [PipeServe HTTP/mTLS client](https://github.com/Dockpipe-Industries/pipeserve/pull/18).

The Linux proof lives in `workflows/native.debug`. The standalone PipeLang
runner verifies the selected SDK, compiles an object, links and executes it,
and checks that an unbound `XGetEventData` call produces the expected source
diagnostic without an object. It also verifies literal arguments and bounded
dual-stream capture. A hosted PipeLang probe cancels a running tool through an
explicit caller token. The companion C++ fixture probes descriptor exhaustion,
reaping after a refused signal, timeout, live cancellation, and descendant-held pipes in normal and
ASan/UBSan builds.
