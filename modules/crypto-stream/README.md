# Optional PipeLang.Crypto stream package 0.1.0

## Built-in standalone SDK provider

The native SDK installs the standalone and comparison source libraries under
`share/pipelang-model/native-application/crypto`. Use their descriptors with
the pinned `PipeLang.Native` SDK library. Pass the adjacent `crypto.json` and
its SHA-256 to `pipelang build --native-dependencies` and
`--native-dependencies-sha256`. Verify the enclosing SDK manifest first.
The provider receipt binds the native manifest to the target and the source
inventory of TF-PSA-Crypto 1.1.2. The compiler checks each archive digest,
object architecture and exported operation signature before use.

Linux, macOS and Windows on x64 and ARM64 use the SDK's pinned SHA-256
driver and `mbedtls_ct_memcmp`. There is no TLS or network prerequisite.
The runtime ticket owns one provider context and releases it on finish,
abort, cancellation, failed update or invocation cleanup. A process may
hold 16 live contexts. Run the DockPipe release workflow for the installed
known answers, comparison and refusal tests on the selected native host.

## Independently provisioned Rust stream adapter

The independent package supplies the `PipeLang.Crypto` source
library and `PipeLang::CryptoStream` native adapter target. It consumes an
explicitly provisioned maintained `sha2=0.10.9` stream ABI2 artifact from the
existing crypto owner. It does not build or acquire that dependency. The original
crypto ABI1, consumers, pins and core SDK installation remain separate.

Use the Rust provider receipt for the build host. Linux x86_64 requires
`x86_64-unknown-linux-gnu` and Linux AArch64 requires
`aarch64-unknown-linux-gnu`. macOS uses `x86_64-apple-darwin` and
`aarch64-apple-darwin`. Windows LLVM-MinGW uses `x86_64-pc-windows-gnullvm`
and `aarch64-pc-windows-gnullvm`. The installed native manifest identifies
the corresponding PipeLang target. Verify each provider independently
on its native runner before promoting it.

The source interface is `Sha256Streams`. `BeginSha256(maximumBytes)` returns an
opaque positive `int` owned by that provider instance. Maximum bytes may be zero
and must be at most 2,305,843,009,213,693,951 (the SHA256 bit-count ceiling).
`UpdateSha256(hash, bytes, token)` consumes a bounded ByteBuffer without retaining
it. Chunks remain at most 1 MiB. `FinishSha256(hash, token)` produces exact signed
`byteCount` and 64 lowercase hex characters, then seals the context. Close remains
required. Negative limits and handles are checked before unsigned conversion.

The header-only `StreamAdapter<Contract,CryptoFailure,Sha256Digest>` implements
actual generated host interfaces, with typed Success/Failure/Cancelled results.
The adapter holds one private maintained-provider owner, a mutex and 64 fixed
local slots. Live/sealed slots remain bounded by the provider-wide 64-context and
16-owner caps. Copy/move are forbidden. Destruction closes the provider owner,
including every active/sealed/failed context. Native callers must retain the
adapter until outstanding calls complete; destruction concurrent with use is not
an admitted lifecycle. Tokens are method arguments and are never stored.

Source handles are globally unique provider generations, validated against the
adapter's own ledger before FFI. Foreign, negative and stale identities cannot
access or release another adapter's state. Closed local tombstones make repeated
Close successful even after another adapter reuses the provider's tombstone.
This guarantee lasts until that local slot is replaced by a later successful
Begin. Then the old identity is stale and Close returns Failure. There is no
unbounded closed-handle history.

An admitted active update/finish failure or cancellation closes the context and
retains only its local closed tombstone. Cancellation is checked before and after
bounded provider operations, and before returning the encoded digest. A cancelled
update may already have consumed bytes; its handle cannot be retried or finalized.
Begin a fresh stream if the application chooses to retry the whole input. Invalid
or sealed handle calls are refused before provider work. A caught provider panic
or invalid owner disables the adapter rather than silently replacing its owner.

`CryptoFailure.code` maps expected boundary failures to `crypto.invalid_limit`,
`crypto.invalid_context`, `crypto.message_limit`, `crypto.chunk_limit`,
`crypto.context_limit`, `crypto.owner_limit`, `crypto.invalid_argument`,
`crypto.invalid_state`, `crypto.invalid_owner`, `crypto.identifier_limit`,
`crypto.provider_unavailable`, `crypto.abi_version`, `crypto.provider_failure`,
`crypto.invalid_provider_output`, `crypto.memory_limit`, or `crypto.cancelled`.
Unexpected native exceptions retain the ordinary generated host boundary.

Configure this module with an exact installed `PipeLangModel` SDK and these
explicit inputs: `PIPELANG_CORE_MANIFEST_SHA256`,
`PIPELANG_CRYPTO_PROVIDER_PREFIX`, `PIPELANG_CRYPTO_PROVIDER_LIBRARY_SHA256`,
`PIPELANG_CRYPTO_PROVIDER_HEADER_SHA256`, `PIPELANG_CRYPTO_PROVIDER_LOCK_SHA256`,
`PIPELANG_CRYPTO_PROVIDER_RECEIPT`, and `PIPELANG_CRYPTO_PROVIDER_RECEIPT_SHA256`.
The receipt's artifact/lock/target must match the selected inputs. CMake performs
no downloads or automatic installation. Choose an independent install prefix
outside the core SDK. The optional package owns a separate SDK-tool manifest over
its include, lib and package-share roots; the core SDK's 16 roots are unchanged.

A relocated consumer supplies that manifest's exact
`PIPELANG_CRYPTO_STREAM_MANIFEST_SHA256` plus its selected core SDK manifest pin.
Package loading verifies both inventories before source generation. The exported
`PipeLangCryptoStream_SOURCE_LIBRARY_DIRECTORY` and
`PipeLangCryptoStream_SOURCE_LIBRARY_SHA256` identify the installed descriptor.
The descriptor pins every source file. This package does not add a default core
source library or change an existing application consumer.

`tests/crypto-stream` is the dedicated installed consumer. Source owns assertions
for known answers, partitions, binary bytes, exact/over limits, lifecycle/custody,
64-context admission, destructor reclaim, cancellation and cleanup. Native code
supplies bounded bytes and actual providers/tokens. Linux linker wrappers always
delegate real ABI2 Update/Finish once and can cancel the actual independent probe
token immediately after the selected provider returns. Source selects that effect
and checks its typed result, invocation counts and consumed-byte retry refusal.
No test hook or fake provider enters the production adapter.

The consumer explicitly selects the existing finite 33,554,432 evaluation-step
profile for the one complete 16-case invocation. Initialization and cleanup keep
their 65,536 defaults. This accommodates every split of the short known vectors,
two partitions of 512 MiB, and the fixed lifetime/cancellation campaign in one
Source invocation. It adds no Source pumping, hidden batches, global limits or
workload-containment changes. This fixture profile is not acceptance for arbitrary
input sizes or schedules.

The 512 MiB ASCII-a fixture retains bounded chunks and verifies exact counts and
both independently partitioned streams against a hardcoded Source expected hash.
That answer was independently obtained using maintained OpenSSL SHA256 over exactly
536,870,912 streamed ASCII-a bytes under the existing containment limits, with
explicit OpenSSL/libcrypto identities. The native fixture never supplies expected
hashes. This is a separate local cryptographic oracle, not standards certification.
Published empty/abc/56-byte/112-byte/million-a vectors supply additional known
answers; the explicit binary vector is bytes 0 through 255 with its source-pinned
expected hex. Cancellation cases also refill all 64 slots after each cancelled
stream to verify actual provider reclaim beyond local stale-handle refusal.

Status: locally qualified on Linux x86_64. All sixteen Source-owned cases pass
normally, with generated code/adapter/native fixture under C++ ASan/UBSan/leak
checks, and after unchanged optional-package relocation with installed-only
headers, source libraries and provider archive. Twelve explicit identity and
install-alias refusals, repeated package loading and unchanged core SDK checks
also pass. The package remains uncommitted and unpublished; no active consumer
pin or core SDK default changed. These results cover this finite fixture profile,
not arbitrary inputs or hostile install-directory races.
C++ sanitizers do not instrument maintained Rust internals. The installed TLS
Rustls jobs also compile the standalone binding and exercise the Rust stream
adapter against the selected archive on each host. Windows CNG,
I/O, output, serialization and application policy remain outside
this optional package. The selected existing native artifact lacks its complete
upstream license/notice bundle; retain its exact receipt and Cargo.lock for local
qualification, and complete redistributable upstream notices before publication.
Artifact hash pins establish selected-byte integrity, not publisher authenticity.

## Standalone SHA-256

Configure the optional package with `-DPIPELANG_CRYPTO_WITH_NATIVE_BINDING=ON`
and the same explicit SDK and maintained-provider pins described above. This
installs the ordinary source library `PipeLang.Crypto.Standalone` under
`share/pipelang-crypto-stream/standalone` and its native dependency manifest
at `lib/pipelang-crypto-native.json`. Add its checksum-pinned source descriptor
and the installed `PipeLang.Native` SDK library to the application's source
references. Pass the manifest and its SHA-256 to `pipelang build` as
`--native-dependencies` and `--native-dependencies-sha256`. The manifest
selects the adapter and a relocatable projection of the pinned maintained
provider's SHA-256 exports. The complete provider archive and its build
receipt also remain in the optional package.

Import `PipeLang.Crypto` from ordinary synchronous direct-native code.
`Sha256.Hash(bytes, token)` accepts a `ByteBuffer` of up to 1 MiB and returns
exactly 32 owned digest bytes. `Sha256.Begin(maximumBytes, token)` creates a
stream and enforces the caller's byte budget from zero through
2,305,843,009,213,693,951 bytes. Pass up to 1 MiB at a time to
`stream.Update(bytes, token)`, then use `stream.Finish(token)` to return
the same 32-byte representation. `stream.Abort()` releases a stream early.

The invocation owns the stream's native state. A second reference to the same
stream shares its ticket and the runtime allows only one borrow at a time.
Each stream reserves one of the maintained provider's 16 owner slots. Close
streams as soon as their input is complete to return those slots to the
provider. Successful finish, abort, update failure, and cancellation consume
the ticket. Calls with a live token against a consumed ticket report
`crypto.closed`. An update beyond the running limit reports
`crypto.message_limit` and releases the state. The provider never publishes a
prefix digest for that stream. Cancellation is checked before and after
bounded provider operations. If an explicit token cancels before provider
entry, the source binding attempts cleanup without that token. The runtime
reclaims any remaining tickets at invocation exit.

Run `workflows/crypto.build/config.yml` to build the pinned provider and its
receipt with the existing bounded workflow. To use a newer independently
qualified runner supplied by the installed SDK, pass its published hash as
`PIPELANG_CRYPTO_RUNNER_SHA256`.

Then run `workflows/crypto.standalone/config.yml` with the independently
verified inputs required by its verification script. This installs and
relocates the optional package, verifies the manifest, and uses the installed
`pipelang build` command to qualify known vectors, exact and exceeded limits,
two partitions of 4 MiB, ownership, cleanup and cancellation. It also compiles
a separate PipeLang consumer that checks all 129 pinned descriptor digests in
a single invocation. The descriptor inputs are the canonical JSON files
written by the [PipeServe #18 MCP descriptor verifier](https://github.com/Dockpipe-Industries/pipeserve/blob/f47a13b39b4b4d0ebb0e8eb97cecb6b06be2f7b4/tests/native-http-client/src/McpDescriptors.pipe),
stored as `<tool-name>.json` without modifying their bytes. The digest pins
come from [the fixed MCP acceptance inventory](https://github.com/Dockpipe-Industries/dockpipe-mcp/blob/658fc0bb46310b4a6f9ab809d8ae5a9e80a29227/workflows/acceptance/assets/scripts/legacy-tool-descriptors.sha256.json).
The consumer reads the files and compares each digest in PipeLang.

## Optional fixed-width comparison

The standalone SHA-256 library exposes `Sha256.HashAsync` for a bounded
one-shot message. It dispatches the same `sha256_hash` operation as `Hash`.
The incremental ticket operations remain synchronous.

For callers that compare binary digests, install the separate
`PipeLang.Crypto.Comparison` source library and its matching native descriptor.
`DigestComparison.Equal256Async` accepts exactly two 32-byte buffers. The
method checks both lengths before copying either input. A successful false
result means different digests. Cancellation, a malformed input and a provider
failure are distinct outcomes. The caller owns credential syntax, storage and
authorization. The fixed-size comparison uses OpenSSL CRYPTO_memcmp. This
guarantee applies only to that comparison, not parsing or hashing.

The installed OpenSSL TLS job also exercises the standalone library on Linux,
macOS and Windows, each on x64 and ARM64. It reuses the admitted libcrypto
archive and headers. A test-only observer counts calls before and after
cancellation. A second build compiles the original binding without that
observer for the installed CLI. The PipeLang consumer checks equal and unequal
inputs, malformed lengths, recovery and timer cancellation. The SDK default
and the separate Rust stream adapter retain their own tests.

Use DockPipe with `--workflow-file workflows/crypto.comparison/config.yml`
on Linux x64 or ARM64. Select the installed SDK, containment runner, LLVM compiler and
link SDK with the same `PIPELANG_CRYPTO_*` inputs as the standalone workflow.
Set `PIPELANG_CRYPTO_LINKER` to the absolute linker path. Supply a fresh
absolute `PIPELANG_COMPARISON_PROOF` outside the source tree, a static
libcrypto archive in `PIPELANG_COMPARISON_ARCHIVE` and an OpenSSL include
tree in `PIPELANG_COMPARISON_INCLUDE`. Pin both inputs using their respective
`_SHA256` variables. The include pin covers the SHA-256 listing produced in
the include directory with bytewise path ordering, as follows.

```sh
export LC_ALL=C
find . -type f -print0 | sort -z | xargs -0 sha256sum | sha256sum
```

The workflow relocates the two descriptors before compiling the consumer.
Verify the linked symbol and test equal and unequal pairs, invalid individual
lengths, an incomplete native packet, cancellation and subsequent recovery.
A transport that already supplies the same pinned libcrypto archive must
declare it only once. A package with Rustls can select this comparison
provider independently of its TLS provider.
