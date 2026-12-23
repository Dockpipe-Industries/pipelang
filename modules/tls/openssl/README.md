# OpenSSL TLS streams

`PipeLang::Tls` is an optional installed Linux x64 CMake package for verified
TLS over a caller-owned connected duplex transport. The selected provider is
OpenSSL 3.5.10. Installation and consumer configuration check the exact
provider version and both static archive digests. The package installs the
wrapper archive and public headers. Consumers supply the admitted OpenSSL
archives separately.

## Stream contract

- `connect`, `accept`, and `acceptServerOnly` consume the transport on every outcome. One owner
  makes serialized calls on a stream. The transport implements bounded
  partial binary I/O, and its destructor promptly releases the connection.
  The same absolute monotonic deadline and cancellation token can be supplied
  to connect, handshake, I/O and close. Each transport callback receives them.
- Client verification uses explicit in-memory CA roots and the expected
  DNS hostname or literal IP address. `accept` requires a verified client certificate.
  A client can supply a certificate and key for mTLS. Trust PEM and identity
  PEM are each bounded at 256 KiB per input, with at most 64 certificates in an
  identity chain and up to 256 anchors in the trust store. Supply an unencrypted private key and a leaf-first chain.
  `TlsStream::peer()` reports the accepted protocol, group and SHA-256
  fingerprint of the verified leaf.
  `acceptServerOnly` takes the server chain and key and skips requesting a
  client certificate. For that session, `peer().hasVerifiedPeer` is false and
  the fingerprint array has no identity meaning.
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
This installs `PipeLang::TlsByteStreams`, which consumes an owned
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
or `Abort`. An empty successful read is authenticated EOF. A failed or
cancelled close reports whether it retired the ticket. Abort releases the
session without network I/O when dispatched. Invocation teardown disposes
remaining sessions, including when cancellation skips an abort. Calls share the original absolute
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
with the installed SDK manifest and provider pins. The
[native handoff](../../../workflows/tls.stream/README.md) builds the binding
directly on Linux x64 and ARM64. The installed compiler admits the native
and support archives using its ordinary dependency manifest.

The Linux x64 source fixture uses two ordinary PipeLang processes and one
reusable 16 KiB binary pattern. It verifies hybrid negotiation and both peer
fingerprints, the inherited deadline, stale ticket refusal, exactly 10 MiB
and the first excess byte, live cancellation after partial consumption,
a stalled handshake, wrong IP, untrusted server and absent or untrusted
client credentials, followed by another successful transfer. The receiver
invokes `Tls.DigestToLimit`, which uses the installed ByteStreams transfer
with one 16 KiB chunk and a streaming SHA-256 sink. It returns only a digest
and an accepted byte count. Both peer processes peaked at 7,131,136 bytes
combined in the exact-limit workload cgroup. ASan/UBSan checks cover scoped resource publication, lease
isolation, retirement, capacity, and invocation cleanup.

| Installed source proof artifact | SHA-256 |
| --- | --- |
| SDK manifest | `c24a77f30d0720e4e107f856132bf7c713e15fca877acbf829d52dced9e323b9` |
| Native dependency manifest | `8f7c883d318131557046a04624ddf5336c2ebcd1a67bd534e4fc1e8410de79be` |
| TLS native archive | `48d23e3020f8ed22fdff03bf66b056acdbf322d746cf9a4ef90a9017a198940c` |
| TLS ByteStreams archive | `e339b7886ead74ab20badcee1793a76f74d1970f0e9e7908905f5e9e4ff50d11` |
| TLS wrapper archive | `b1a13997b195bf5a073955f73f137fa4d53e930488c8db4c658cd9dc7d5c2db4` |
| SDK ByteStreams archive | `71b95f0070faa491724677061523d3b35b1320846412e20ab52387fa39edb801` |
| OpenSSL 3.5.10 static profile `libssl.a` | `36912980572b1ae03ea49db96eb93da6a610a5473ae997dd4469d3da6cb4b107` |
| OpenSSL 3.5.10 static profile `libcrypto.a` | `b044167ce2ccb0a5f8070679b9f0a4a0ed83735635d523a324f51bed0ccbf662` |

The provider proof also covers compatibility with the pinned OpenSSL 3.0.2
fixture and downgrade refusals against classical-only TLS 1.3 and TLS 1.2
peers. The cross-project trust review remains under #105, and PipeServe owns
the product's HTTP policy and replay.

## Linux x64 server-only HTTPS catalog proof

`Tls.AcceptServerOnly` is an explicit alternative to the mTLS listener. The
installed handoff workflow tests a no-certificate client against the required
hybrid policy and checks both sides of the peer identity contract. The server
reports an empty verified-peer fingerprint, and the client verifies the
server's leaf fingerprint and literal loopback IP. The same workflow checks
missing-client refusal through `Tls.Accept`.

The optional catalog consumer is an ordinary PipeLang executable. It binds an
ephemeral IPv4 loopback port, serves two fixed HTTP paths, and writes TLS
records from bounded slices. Its private test workspaces use synthetic
credentials. The pinned MCP replay DockPipe CLI runs with the fixture CA as
its only trust input and no client credentials. The driver checks three outcomes.

- The CLI fetches both catalog and archive and installs exactly the pinned
  archive bytes into the private package store.
- An unrelated CA causes the CLI to reject the handshake before the catalog
  is served, and the server retires the TCP handoff.
- The CLI refuses a same-size archive with one changed byte while retaining
  the original digest in both the catalog and the CLI argument. The failed
  installs leave no published archive in their stores.

Run the SDK build and installed handoff with the absolute pinned tool and
artifact paths. Use a fresh proof location outside the checkout.

```sh
"$DOCKPIPE_BIN" --workflow-file workflows/build/config.yml
export PIPELANG_TLS_SDK_PREFIX=/absolute/path/to/fresh-proof/sdk
export PIPELANG_TLS_SDK_SHA256="$(sha256sum "$PIPELANG_TLS_SDK_PREFIX/share/pipelang-model/sdk-manifest.json" | cut -d ' ' -f 1)"
export PIPELANG_TLS_RUNNER_SHA256="$(sha256sum "$PIPELANG_TLS_SDK_PREFIX/bin/pipelang-contained" | cut -d ' ' -f 1)"
export PIPELANG_TLS_OPENSSL_ROOT=/absolute/path/to/static-openssl-3.5.10
export PIPELANG_TLS_OPENSSL_SSL_SHA256=36912980572b1ae03ea49db96eb93da6a610a5473ae997dd4469d3da6cb4b107
export PIPELANG_TLS_OPENSSL_CRYPTO_SHA256=b044167ce2ccb0a5f8070679b9f0a4a0ed83735635d523a324f51bed0ccbf662
export PIPELANG_TLS_LLC=/absolute/path/to/llc
export PIPELANG_TLS_STREAM_PROOF=/absolute/path/to/fresh-handoff-proof
export PIPELANG_TLS_MCP_CLI=/absolute/path/to/pinned-dockpipe-rest-runtime
export PIPELANG_TLS_MCP_ARCHIVE=/absolute/path/to/dockpipe-workflow-dockpipe-mcp-0.1.0.tar.gz
"$DOCKPIPE_BIN" --workflow-file workflows/tls.stream/handoff.config.yml
```

Supply the published DockPipe build from the repository lock for
`DOCKPIPE_BIN`. The catalog driver checks the replay binary and archive
against the consumer pins from [PipeServe PR #18](https://github.com/Dockpipe-Industries/pipeserve/pull/18).
The separate MCP adapter and its missing-certificate check remain in the
[pinned acceptance harness](https://github.com/Dockpipe-Industries/dockpipe-mcp/blob/658fc0bb46310b4a6f9ab809d8ae5a9e80a29227/workflows/acceptance/assets/scripts/adapter_contract.py).

The 2026-12-05 Linux x64 proof used PipeLang implementation
`a42f56ac61e12b03cf654c63b9aa0294324416ff` on dev
`f99d30a115a70b4dc8c6142790f69d96bf84f986`, GCC 11.4.0, LLVM 15.0.7 and
GNU ld 2.38. The repository build and check workflows completed. The
installed handoff passed the catalog cases and existing deadline, cancellation,
ownership and mTLS cases. The catalog binary's dependency manifest includes the
installed TLS provider and excludes the separate handoff test witnesses.
The installed C++ provider workflow also passed normal and ASan/UBSan checks
using the socket-enabled OpenSSL 3.5.10 pins in the provider table above.
Both listeners refused classical-only TLS 1.3 and TLS 1.2 under the
required-hybrid policy.

| Proof artifact | SHA-256 |
| --- | --- |
| Installed PipeLang SDK manifest | `0ab5da86287fb62b3e5e7452e4ac5891769d0d434ad11643f3f62af0c07521fa` |
| Installed direct-native link SDK manifest | `3299a3a0010c26644a93cd4bef6dcb8c79df02948f4cd091d8ae53351bed3e7f` |
| Catalog native dependency manifest | `036754b5e1937275be16ef2f67a5fbed0e40085da29835c1706648f0e877fa9c` |
| Direct-native catalog executable | `112f0c5252f2adf47e08ddfed4fd0f58655547f17a36cfe0e2d03ba1f64ea4fd` |
| DockPipe 0.6.33 Linux x64 workflow-runner archive | `155388633f1f8ee31512a837555dfe8db445d4f8694adc38d9cc62820e40cafb` |
| MCP replay DockPipe REST CLI (dev+`1aaf129c1417`) | `91616ab3d23c1243d29a125989191530bf6e498f3b2a038d159d7b3d5acf4cad` |
| MCP replay direct adapter | `baef323edf7a817b5be87ee30384dd0ba38b632758dd319f0bea6274fa3acee0` |
| MCP workflow archive, 680,237 bytes | `60797faa4dd1e3b12636d4d50d4bf076a591521e6278ccca2455ffee8d963bc5` |

The pinned MCP replay at `658fc0bb46310b4a6f9ab809d8ae5a9e80a29227`
used this native catalog for package installation. The separate adapter refused
a client without a certificate, and all 129 installed tool descriptors matched
the pinned baseline. Hosted CI, the full default test workflow, the optional
Chromium replay and release qualification are separate gates.
