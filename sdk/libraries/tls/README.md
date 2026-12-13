# PipeLang TLS

Import `PipeLang.Tls` in an ordinary Linux x64 or ARM64 direct-native application. Use
`Tls.Connect` or `Tls.Accept` with a connected `Tcp` ticket and explicit PEM
credentials. Set `TlsKeyExchange.RequireX25519MLKEM768` to require TLS 1.3 and
that group. The client supplies the expected literal IP. The server requires
a verified client certificate when using `Tls.Accept`. The returned session exposes the verified leaf
SHA-256, negotiated protocol and group, and inherited monotonic deadline.

Before announcing mutual TLS readiness, await `Tls.PrepareServerAsync`
with the same credentials and policy used for accept. Preparation loads the
provider configuration and checks the key pair without opening a socket.
It retains no handles. Keep the validated bytes unchanged until accept.

Use the absolute TCP accept deadline as the hard upper bound. Pass handshake
and request durations of 1 through 86,400,000 ms to `Tls.AcceptBoundedAsync`.
The request budget starts after handshake and covers all reads and writes.
Use `Tls.CloseUntilAsync` with a separate absolute deadline for shutdown.
All three phases are capped by the TCP deadline, even when a phase starts late.

Use `Tls.AcceptServerOnly(ticket, certificateChainPem, privateKeyPem, policy, token)`
for a listener that presents its server identity without requesting a client
certificate. This mode takes a leaf-first certificate chain and its key. The
returned `TlsSession.verifiedPeerSha256` is the empty string. The key exchange
policy applies to either listener, and clients still supply a CA and expected IP.

An accepted handoff invalidates the original TCP ticket and the invocation
owns the new session. On failure or cancellation, `TlsUpgradeError.tcpTicketConsumed`
reports whether the upgrade took ownership. A true value means the original
ticket was invalidated and TLS is responsible for cleanup. A false value
means this upgrade did not take the ticket. The caller can keep or close
a ticket it still owns. Use the same session for bounded partial `Read` and
`Write` calls. An empty successful read reports authenticated EOF. `Close`
sends the TLS shutdown marker and releases ownership. On failure or
cancellation, `TlsCloseError.sessionRetired` reports whether this call
retired the session. `Abort` releases ownership without network I/O when
dispatched. If invocation cancellation skips dispatch, teardown disposes the
outstanding session.
Each call borrows its cancellation signal for the duration of the operation.

Use `Tls.DigestToLimit` to validate a large binary stream in a bounded
SHA-256 sink. Success reports the digest and an accepted byte count. Failure
or cancellation reports the accepted prefix length. An excess byte after
the limit fails the transfer and releases the session. If Rustls reports
`tls.digest_unavailable`, the request consumed zero bytes and the session
can still be used.

The source library is part of the installed PipeLang SDK. Select a native
provider by pinning its dependency manifest when linking the application.
[OpenSSL](../../../modules/tls/openssl/README.md) uses the optional TLS
package with `PIPELANG_TLS_WITH_BYTE_STREAMS=ON` and
`PIPELANG_TLS_WITH_NATIVE_BINDING=ON`. Its manifest pins the binding, TLS,
ByteStreams and provider archives. [Rustls](../../../modules/tls/rustls/README.md)
installs a manifest beside its pinned AWS-LC and SHA-256 dependencies and
the binding archive. Both manifests declare `tls_abort` in
`nonblocking_operations`. HTTP framing, redirects, proxies and other HTTP policy
belong to PipeServe.

## Async inbound hosts

An ordinary installed PipeLang application can await
`Tcp.AcceptAsync(listener, deadline, token)`. Pass the resulting connected
ticket to `Tls.AcceptAsync` for mTLS or `Tls.AcceptServerOnlyAsync` for
server-only TLS. A client can use `Tcp.ConnectAsync` and `Tls.ConnectAsync`
with the same provider manifest. The accepted connection's monotonic deadline
applies to the handshake, I/O and graceful shutdown.

Use `Tls.ReadAsync`, `Tls.WriteAsync` and `Tls.CloseAsync` for the session.
Reads and writes each admit 1–65,536 bytes. Handle partial writes using the
returned byte count. An upgrade failure or cancellation carries
`tcpTicketConsumed`. Close a retained ticket with `Tcp.Close`. After a
successful upgrade, use `Tls.Abort` in `finally` if the session still
belongs to the caller. A provider I/O failure can retire the session. Treat
`tls.closed` from cleanup as confirmation that the ticket is gone. A failed
or cancelled `Tls.CloseAsync` reports
`sessionRetired`; use that field to decide whether cleanup still owns it.
Mutual TLS reports the verified peer SHA-256 fingerprint for the application's
allowlist.

A task scope serializes queued native calls on its bounded host worker and
resumes source code on the owner thread. Use independent execution scopes for
peers that must make simultaneous I/O progress. An accept can hold its worker
until a connection, deadline, or cancellation arrives. Owner polling can
complete a cancelled queued operation while the worker is occupied.

For a gradual PipeServe migration, keep the generated C++ hosting entry and its
host interfaces available for existing CMake consumers. Build a separate
ordinary `pipelang build` executable for the source-owned application and
transport. The source build uses `source Interface` for its ports. Its native
dependency manifest selects the TLS provider and can link a C ABI shim to an
existing application archive. The ordinary executable is the migration entry
for [PipeServe #19](https://github.com/Dockpipe-Industries/pipeserve/issues/19).
