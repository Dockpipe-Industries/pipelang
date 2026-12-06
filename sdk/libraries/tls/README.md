# PipeLang TLS

Import `PipeLang.Tls` in an ordinary Linux x64 direct-native application. Use
`Tls.Connect` or `Tls.Accept` with a connected `Tcp` ticket and explicit PEM
credentials. Set `TlsKeyExchange.RequireX25519MLKEM768` to require TLS 1.3 and
that group. The client supplies the expected literal IP. The server requires
a verified client certificate when using `Tls.Accept`. The returned session exposes the verified leaf
SHA-256, negotiated protocol and group, and inherited monotonic deadline.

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
