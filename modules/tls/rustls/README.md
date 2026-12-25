# Rustls native TLS for PipeLang

PipeLang can link rustls-ffi 0.15.7 with AWS-LC as an optional x64
or ARM64 provider on Linux, macOS and Windows for the installed `PipeLang.Tls` operations. Select its native
dependency manifest at application build time. TCP handoff, credential
packets, deadlines, cancellation and session ownership use the same source
API as OpenSSL.

`Compatible` supports TLS 1.2 and TLS 1.3. `RequireX25519MLKEM768` enables
TLS 1.3 and checks the negotiated IANA group before publishing a session.
A classical group causes `tls.no_shared_group`. A provider that cannot
report a group for a completed required handshake causes
`tls.provider_unsupported`. Clients verify the supplied literal IP with
WebPKI. Mutual TLS servers require a verified client certificate.
Server-only listeners present their identity and leave the peer fingerprint
empty. Fingerprints and the bounded stream digest use the separately pinned
PipeLang SHA-256 capability.

## Installed PipeLang applications

Use the [native handoff](../../../workflows/tls.stream/README.md) with
verified Rustls and crypto prefixes to prepare the binding without CMake.
It preserves the immutable manifest and archive layout described below.

## Standalone dependency and CMake package builds

1. Build Rustls with [the DockPipe dependency workflow](../../../workflows/tls.build/config.yml).
   Supply `PIPELANG_TLS_SDK_PREFIX`, `PIPELANG_TLS_RUNNER_SHA256`,
   `PIPELANG_NATIVE_RESOLVER_PREFIX`, `PIPELANG_NATIVE_TOOLCHAIN` and its
   `_SHA256`, a prepared offline `PIPELANG_NATIVE_CACHE`, the pinned
   `PIPELANG_RUSTLS_ARCHIVE`, and a fresh absolute `PIPELANG_TLS_PROOF`.
   The installed resolver verifies the lock and tools, builds AWS-LC with
   hybrid group preference, and runs the ABI, version and randomness check.
2. Build the existing [PipeLang crypto module](../../crypto/README.md) with
   the same Rust toolchain. Set `PIPELANG_CRYPTO_RUNNER_SHA256` when using
   a different installed containment runner from that workflow's default.
   Use the producer receipts and `SHA256SUMS` files to pin the artifacts.
3. Configure [native-binding](native-binding) against one installed
   PipeLang SDK. Set `CMAKE_PREFIX_PATH` to the SDK and set
   `PIPELANG_TLS_RUSTLS_PREFIX` and `PIPELANG_TLS_CRYPTO_PREFIX` to the two
   provider installations. Supply
   `PIPELANG_TLS_RUSTLS_HEADER_SHA256`, `PIPELANG_TLS_RUSTLS_ARCHIVE_SHA256`,
   `PIPELANG_TLS_CRYPTO_HEADER_SHA256`, `PIPELANG_TLS_CRYPTO_STREAM_HEADER_SHA256`,
   and `PIPELANG_TLS_CRYPTO_ARCHIVE_SHA256` from the verified inventories.
   Build and install the binding. The installer prints the path to the immutable
   `native-<sha256>.json` beside its checksum-named archives in
   `lib/pipelang/tls-rustls` under the install prefix. The neighboring
   `native.json` contains the latest selection.
4. Pin the immutable manifest's SHA-256 and supply `--native-dependencies` and
   `--native-dependencies-sha256` to `pipelang build`. Pin the installed
   SDK and source library references as described in [PipeLang.Tls](../../../sdk/libraries/tls/README.md).
   Select an admitted LLVM `ld.lld` with `--linker` for the static Rust archives.

The provider and crypto archives are static Rust libraries. Keep their toolchain
in sync. Preserve the producer receipts, locks, and complete license inventory
when distributing the installed archives.

## Verify

Run [the TLS handoff workflow](../../../workflows/tls.stream/handoff.config.yml)
with `PIPELANG_TLS_PROVIDER=rustls`, both provider installation prefixes,
`PIPELANG_TLS_RUSTLS_SUMS_SHA256` and `PIPELANG_TLS_CRYPTO_SUMS_SHA256`.
Set `PIPELANG_TLS_SDK_PREFIX`, `PIPELANG_TLS_SDK_SHA256` and
`PIPELANG_TLS_RUNNER_SHA256` to the installed SDK, its manifest digest and
its containment runner digest. Use a fresh absolute proof directory outside
the checkout for `PIPELANG_TLS_STREAM_PROOF`.
`PIPELANG_TLS_LLC` selects the absolute LLVM object code generator.
`PIPELANG_TLS_RUSTLS_LINKER` and `PIPELANG_TLS_RUSTLS_LINKER_SHA256` select
the absolute LLVM linker and its pin.
The workflow verifies both artifact inventories and one installed compiler
SDK, then uses the same source fixture as the OpenSSL lane with synthetic
loopback credentials. It covers mutual TLS, server-only authentication,
trust and IP refusals, classical-only peers, binary I/O, deadline and
cancellation propagation, and cleanup.
