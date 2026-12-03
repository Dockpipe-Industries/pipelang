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

Linux x86-64 with glibc 2.34 or later supplies the process implementation.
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

Each call owns its direct child, streams and wait. Once the child finishes,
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

The API exposes no process handle or caller cleanup obligation. Resource scope
work in #91 can build on the same rule of preserving the primary outcome and
reporting cleanup separately.

The Linux proof lives in `workflows/native.debug`. The standalone PipeLang
runner verifies the selected SDK, compiles an object, links and executes it,
and checks that an unbound `XGetEventData` call produces the expected source
diagnostic without an object. It also verifies literal arguments and bounded
dual-stream capture. A hosted PipeLang probe cancels a running tool through an
explicit caller token. The companion C++ fixture probes descriptor exhaustion,
reaping after a refused signal, timeout, live cancellation, and descendant-held pipes in normal and
ASan/UBSan builds.
