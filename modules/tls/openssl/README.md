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

## Ordinary PipeLang API

Import `PipeLang.Tls` and use `Tls.Connect` or `Tls.Accept` with a connected
TCP ticket and explicit in-memory `TlsCredentials`. On handoff, the original
TCP ticket becomes invalid and the invocation owns the resulting TLS session.
Use its bounded partial `Read` and `Write` operations, followed by `Close`
or `Abort`. An empty successful read is authenticated EOF. An invocation
disposes any session it still owns on exit. Calls share the original absolute
TCP deadline and borrow cancellation for the duration of each native call.

The installed binding uses the checked ABI from [PR #163](https://github.com/Dockpipe-Industries/pipelang/pull/163),
the TCP owner from [PR #161](https://github.com/Dockpipe-Industries/pipelang/pull/161),
and the bounded read/write endpoint contract from [PR #160](https://github.com/Dockpipe-Industries/pipelang/pull/160).
The native resource table releases an uncommitted session when reply validation,
cancellation or result publication prevents the caller from acquiring its ticket.

Build the static provider from the pinned upstream archive through
`workflows/tls.stream/provider.config.yml`. This profile disables dynamic
loading and OpenSSL socket BIOs for the static PipeLang executable, whose
owned TCP transport provides I/O. Build the SDK through
`workflows/build/config.yml` and run `workflows/tls.stream/handoff.config.yml`
with the installed SDK manifest and provider pins below. The workflow builds
the optional TLS package and admits its native and support archives using
the ordinary `pipelang build` dependency manifest.

The Linux x64 source fixture uses two ordinary PipeLang processes and one
reusable 16 KiB binary pattern. It verifies hybrid negotiation and both peer
fingerprints, the inherited deadline, stale ticket refusal, exactly 10 MiB
and the first excess byte, live cancellation after partial consumption,
a stalled handshake, wrong IP, untrusted server and absent or untrusted
client credentials, followed by another successful transfer. Source reads
and writes use the same installed ByteStreams adapter exercised by the C++
transfer fixture. ASan/UBSan checks cover scoped resource publication, lease
isolation, retirement, capacity, and invocation cleanup.

| Installed source proof artifact | SHA-256 |
| --- | --- |
| SDK manifest | `cf68a1da7cffe8dc4bbdcfcec2eae9e56e2e3b6ad9dce17caeb5f71399cc5faa` |
| Native dependency manifest | `fb2f55b01bc0d5532cd6dd38a5766951711144aab93a2c6ec3bebed2f435e6ef` |
| TLS native archive | `2de5ae0b647fe0f41d88d10147b3c3574996d8e1a237a84e02e36a2823e4fa78` |
| TLS ByteStreams archive | `866c7bb2e7447380331bd7fc72f2ceb4d54d38769fab3369a221f631ed70f01f` |
| TLS wrapper archive | `b1a13997b195bf5a073955f73f137fa4d53e930488c8db4c658cd9dc7d5c2db4` |
| OpenSSL 3.5.10 static profile `libssl.a` | `36912980572b1ae03ea49db96eb93da6a610a5473ae997dd4469d3da6cb4b107` |
| OpenSSL 3.5.10 static profile `libcrypto.a` | `b044167ce2ccb0a5f8070679b9f0a4a0ed83735635d523a324f51bed0ccbf662` |

The provider proof also covers compatibility with the pinned OpenSSL 3.0.2
fixture and downgrade refusals against classical-only TLS 1.3 and TLS 1.2
peers. The cross-project trust review remains under #105, and PipeServe owns
the product's HTTP policy and replay.
