# OpenSSL TLS streams

`PipeLang::Tls` is an optional installed Linux x64 CMake package for verified
TLS over a caller-owned connected duplex transport. The selected provider is
OpenSSL 3.5.10. Installation and consumer configuration check the exact
provider version and both static archive digests. The package installs the
wrapper archive and public headers. Consumers supply the admitted OpenSSL
archives separately.

## Stream contract

- `connect` and `accept` consume the transport on every outcome. One owner
  makes serialized calls on a stream. The transport implements bounded
  partial binary I/O, and its destructor promptly releases the connection.
  The same absolute monotonic deadline and cancellation token can be supplied
  to connect, handshake, I/O and close. Each transport callback receives them.
- Client verification uses explicit in-memory CA roots and the expected
  literal IPv4 or IPv6 address. A server requires a verified client certificate.
  A client can supply a certificate and key for mTLS. Trust PEM and identity
  PEM are each bounded at 256 KiB per input, with at most 64 certificates per
  PEM list. Supply an unencrypted private key and a leaf-first chain.
  `TlsStream::peer()` reports the accepted protocol, group and SHA-256
  fingerprint of the verified leaf.
- `Compatible` admits TLS 1.2 and later with the provider's normal group
  policy. `RequireX25519MLKEM768` permits exactly TLS 1.3 and
  X25519MLKEM768 and checks both negotiated values before exposing the stream.
  Session resumption is disabled. A rejected group configuration yields
  `ProviderUnsupported`. `NoSharedGroup` reports a local provider diagnosis
  or mismatch of the negotiated group. A remote peer can send a generic
  handshake alert for several different reasons, yielding `HandshakeFailed`.
- Pass a nonempty buffer of at most 64 KiB to each read or write. Successful
  transfers can be partial. Only an authenticated close marker yields
  `EndOfStream`. Transport EOF yields `Truncated`. Timeout, cancellation
  and failed I/O release the underlying connection. A failed write must be
  treated as terminal because the peer may have received a prefix.
- `close` sends the authenticated shutdown marker within the same deadline
  and releases the transport. Destruction releases it without network I/O.
  Failures carry typed outcomes without provider error strings, IPs, paths,
  keys, certificates or application payload. HTTP policy belongs to PipeServe.

## Reproduce the installed-provider proof

Run the locked DockPipe with an exact installed PipeLangModel SDK and a
fresh absolute proof directory. The workflow uses repository-native aggregate
and unit containment. It builds and installs the wrapper, builds a separate
consumer using only installed package paths, deliberately alters one provider
archive to check admission, then repeats the consumer contract with ASan and
UBSan instrumenting the wrapper and fixture.

```sh
export DOCKPIPE_BIN=/absolute/path/to/locked/dockpipe
export PIPELANG_TLS_SDK_PREFIX=/absolute/path/to/installed/pipelang
export PIPELANG_TLS_RUNNER_SHA256=ea2a994d1f4eb86573746a4936f98d5c364cfb7606516fef568ebb7847cfbead
export PIPELANG_TLS_OPENSSL_ROOT=/absolute/path/to/admitted/openssl
export PIPELANG_TLS_OPENSSL_VERSION=3.5.10
export PIPELANG_TLS_OPENSSL_SSL_SHA256=bbadc25b63b68369f6b499507595387f988ad5107f6cdb61d56bfd722ef21b89
export PIPELANG_TLS_OPENSSL_CRYPTO_SHA256=effee4b0e60def460d076e464436f0fd48b5988b45e5acf22302c56a266633cd
export PIPELANG_TLS_STREAM_PROOF=/absolute/path/to/fresh-proof
"$DOCKPIPE_BIN" --workflow-file workflows/tls.stream/config.yml
```

Local Linux x64 evidence used GCC 11.4, DockPipe 0.6.33 from the repository
lock, and the PipeLangModel 0.1.0 SDK used by the PipeServe #18 evidence.
Its manifest SHA-256 is
`1f2f3a784cfeebc0093f13138c111fa9f07ee18a186925da2b8ed2172fd6a949`
and its runner SHA-256 is
`ea2a994d1f4eb86573746a4936f98d5c364cfb7606516fef568ebb7847cfbead`.
The fixture made disposable credentials locally and exchanged fragmented
ciphertext across connected local sockets. Its downstream test counted and
verified bytes as they arrived. It held one 7,907-byte read buffer and one
64 KiB producer buffer while transferring 10 MiB in exact-limit and over-limit
cases. A separate run cancelled after partial consumption.

| Artifact | SHA-256 |
| --- | --- |
| OpenSSL 3.5.10 upstream release archive | `809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03` |
| OpenSSL 3.5.10 Linux x64 `libssl.a` | `bbadc25b63b68369f6b499507595387f988ad5107f6cdb61d56bfd722ef21b89` |
| OpenSSL 3.5.10 Linux x64 `libcrypto.a` | `effee4b0e60def460d076e464436f0fd48b5988b45e5acf22302c56a266633cd` |
| Ubuntu `libssl-dev_3.0.2-0ubuntu1.31_amd64.deb` compatibility fixture | `e14da6ea26fb1c9de9009e6a882d6a44b0aaa44d2c49da86be5521edf2f5d64d` |
| Ubuntu compatibility `libssl.a` | `b4aeb7b7eba726cce06df82153b1f6176a303e3129fbc4182950f9bc9dc8eb05` |
| Ubuntu compatibility `libcrypto.a` | `54815047d3e862453d1c22bba179532c6fe19ba86cd8e9f28cbcdbb3d2bdd6f9` |

The upstream release checksum was checked against the publisher. The local
3.5.10 archives came from the provider used in PipeServe #18. Rebuilt archives
may have different hashes. Pin and qualify the specific artifacts before
installing or consuming them. Retain the OpenSSL release license and notices
when distributing binaries linked with the provider.
[OpenSSL 3.5.10 release](https://github.com/openssl/openssl/releases/tag/openssl-3.5.10)
· [PipeServe #18 evidence](https://github.com/Dockpipe-Industries/pipeserve/blob/c65a7cf4559868d5f734b154d603505341df8b29/docs/outbound-client.md)

## Shared byte-stream adapter

Set `PIPELANG_TLS_WITH_BYTE_STREAMS=ON` and supply an installed SDK containing
`PipeLang::ByteStreams` from [PipeLang PR #160](https://github.com/Dockpipe-Industries/pipelang/pull/160).
This installs `PipeLang::TlsByteStreams`, which consumes a verified
`TlsStream` and implements both bounded endpoint interfaces. It forwards the
shared cancellation token and deadline. `finish` sends the authenticated
shutdown marker. The endpoint's context-free `close` releases ownership
immediately. The focused workflow uses the same option to run the exact
limit, over-limit and partial cancellation tests through `transferBytes`.
The 3.5.10 normal and ASan/UBSan installed-consumer checks used PR #160 at
`a649538cf77cd3ce8c709814bf4bbeec66771cc8` with SDK manifest SHA-256
`46a4732b6b9f6bfd2894992cda8f8813a026e233e00e7c109f26f448edce55ce`.

## Ordinary PipeLang integration

- #155 supplies the checked ordinary native dependency binding and artifact
  admission. Its provider receives a call-scoped byte view and cancellation
  poll. The TLS integration still needs an owner transfer through this boundary.
  [Binding PR #163](https://github.com/Dockpipe-Industries/pipelang/pull/163)
- #157 supplies connected TCP ownership and the connect deadline. Integrate
  by consuming its connected stream and forwarding the same monotonic
  deadline and cancellation state through the transport boundary. The TCP SDK
  exposes invocation-owned tickets and keeps the underlying socket owner private.
  [TCP PR #161](https://github.com/Dockpipe-Industries/pipelang/pull/161)
- #85 supplies the shared bounded stream contract and the source-level limit
  and cancellation proof. Repeat the 10 MiB test against that contract from a
  clean direct-native client and fixture authored in PipeLang.
- #105 owns the cross-project trust and provider audit.

The contained proof covers the installed native provider, transport and shared
byte-stream boundaries. The source-only PipeLang consumer, TCP ownership
transfer and end-to-end connect deadline require the integration above.

## Direct-native handoff evidence

The integration checkout combines #85 at `a649538`, #157 at `86cf67d`, and
#155 at `1123d8e`. The native provider consumes a connected TCP ticket from its
active call scope. The host returns the descriptor and the original absolute
monotonic deadline. The old ticket becomes invalid. The descriptor and the
call-scoped cancellation poll remain inside the native provider.

The contained `workflows/tls.stream/handoff.config.yml` run used two ordinary
PipeLang processes. Their source bound an ephemeral listener, connected and
accepted, invoked the named TLS effect, and compared the negotiated protocol,
group, verified leaf fingerprint, and inherited deadline. The native witness
exchanged a byte and the receiver observed authenticated EOF. The combined
native TCP workflow also passed the descriptor, handoff, and ASan/UBSan cases.

Build the provider with the pinned source archive through
`workflows/tls.stream/provider.config.yml`. This static profile disables
dynamic loading and OpenSSL socket BIOs because PipeLang supplies its own
transport. The exact artifacts for the installed witness were:

| Artifact | SHA-256 |
| --- | --- |
| Integrated SDK manifest | `12c4ab49268109acf7d07a7fe7d1edd988cf9f55531982532a6415d35ca8b469` |
| OpenSSL 3.5.10 static profile `libssl.a` | `36912980572b1ae03ea49db96eb93da6a610a5473ae997dd4469d3da6cb4b107` |
| OpenSSL 3.5.10 static profile `libcrypto.a` | `b044167ce2ccb0a5f8070679b9f0a4a0ed83735635d523a324f51bed0ccbf662` |

The witness uses a single scoped native call. A reusable source-level TLS
session still requires an invocation-owned lifetime across calls for bounded
read, write, and close, plus the ordinary PipeLang failure and streaming
fixtures.
