# Bounded SDK byte streams

The installed C++ SDK exports `PipeLang::ByteStreams` from the
`PipeLangModel` CMake package. Use
`<pipelang/model/byte_stream.hpp>` for the transport contract and
`<pipelang/model/regular_file_byte_source.hpp>` for a regular file on Linux, macOS or Windows.
The SDK manifest covers the headers and linked archive.

```cpp
using namespace pipelang::model;
using namespace std::chrono_literals;

ByteStreamContext context{ByteStreamContext::Clock::now() + 10s, requestToken};
RegularFileByteSource file;
const auto opened = file.open(admittedAssetPath, context);
if (opened.is_success()) {
    const auto transfer = transferBytes(file, responseBodySink, {64 * 1024, maximumAssetBytes}, context);
    const auto cleanup = file.close();
    // The response owner handles transfer.status, transfer.bytesWritten and cleanup.
}
```

## Progress, limits and ownership

Each endpoint borrows a nonempty byte span for one synchronous step. Read and
write progress consume a positive prefix. A read can also report EOF. A blocked
step reports zero bytes and asks the caller to retry. Failure and cancellation
consume zero bytes for that step. Report progress if the operating system
accepted a prefix before an error, then report the error on the next step. The
pump rejects zero or oversized progress and EOF from a sink as
`InvalidProgress`.

The pump finishes each pending chunk before issuing another read. It allocates
one buffer of `max(1, min(chunkBytes, totalBytes))` bytes, with a per-chunk
ceiling of 1 MiB. It has no read-ahead queue and retains no body on return.
Endpoint and kernel buffering are separate from this bound and belong to the
endpoint owner. Callers may run independent pairs concurrently, with one
driving thread per pair and one operation at a time on each endpoint. The host owns global admission. A host allowing N active transfers
budgets up to N times its configured chunk size plus its endpoint overhead.

The total limit is inclusive. At the limit the pump asks for one byte to
distinguish EOF from excess data. An excess byte is consumed from the source
and withheld from the sink. The returned `bytesWritten` counts the accepted
prefix, including progress in the final write if cancellation arrives during
that step. Delivery and durability depend on the endpoint. A failed transfer
can leave an incomplete response. The caller decides what the wire protocol
permits next. Resuming requires transport-specific progress tracking because
the source may have advanced ahead of the sink. For a framed protocol, supply an endpoint whose EOF
marks the end of the body so the probe cannot consume the next message.

The deadline uses `steady_clock` and is shared across steps. The caller can
carry the same context across connect, handshake and transfer. If cancellation
and timeout are both observed at a boundary, cancellation takes precedence.
The pump allows up to 2 ms between retries and checks the context before each
step. Endpoints make prompt bounded attempts and report backpressure when
they cannot progress. Deadline and cancellation checks run between syscalls.
Regular-file open, stat and read may wait in the filesystem. Kernel scheduling affects observed retry and stop latency.

The transfer borrows endpoints. Each concrete endpoint owns its underlying
resource, provides an idempotent close and releases it on scope exit. Call
close explicitly when its status matters and keep that result alongside the
transfer outcome. Close regular files from the driving thread after progress
has stopped. The file source rejects a final symlink and requires a regular
file. The path uses the existing 1 MiB SDK text size limit.
The caller supplies a path admitted by its own policy, including any
restriction on parent directories or published roots.

## PipeServe alignment

PipeServe's outbound client accumulates response data into a single
`ByteBuffer`. The full-image MCP reference responses exceed that type's
1 MiB ceiling. The recorded reference was 1,100,956 bytes of REST JSON.
The existing ordinary `File.ReadBytes` reads one owned value
and rejects excess input. The native SDK stream carries the same binary bytes
in successive bounded spans. [PipeServe replay evidence](https://github.com/Dockpipe-Industries/pipeserve/blob/c65a7cf4559868d5f734b154d603505341df8b29/docs/outbound-client.md#standalone-pipelang-integration) ·
[Ordinary `File.ReadBytes` and source scope](pipelang-direct-native.md#bounded-file-input) ·
[Effect diagnostics in the ordinary checker](../../src/native/model-compiler/checker.cpp#L1654-L1666)

The standalone stream consumer uses a C++ endpoint boundary. Exposure to
ordinary PipeLang depends on checked installed native bindings and language
resource scopes. TCP and TLS must reuse the context and ownership rules when
they supply concrete transports. [Native bindings #155](https://github.com/Dockpipe-Industries/pipelang/issues/155) ·
[Resource scopes #91](https://github.com/Dockpipe-Industries/pipelang/issues/91) ·
[TCP #157](https://github.com/Dockpipe-Industries/pipelang/issues/157) ·
[TLS #158](https://github.com/Dockpipe-Industries/pipelang/issues/158)

PipeServe owns manifest validation and path confinement, HTTP status and
framing, exact representation lengths, cache and HEAD semantics, limits
on active responses, and request or response scope. Peer disconnect and host
shutdown should cancel that scope. A committed incomplete response must be
terminated and its connection retired when framing is incomplete. The asset
story retains clean Linux x64 and ARM64 browser and wire verification, the
pinned docs artifact and linked assets, and the private mTLS regression.
[Asset delivery #9](https://github.com/Dockpipe-Industries/pipeserve/issues/9) ·
[Request scope #11](https://github.com/Dockpipe-Industries/pipeserve/issues/11)

## Native qualification

The repository build workflow verifies the exact installed SDK manifest,
then copies the consumer to a clean proof directory and uses only that SDK
to configure and link it. The test drives 10 MiB through the independent
pattern producer and validating sink with an 8 KiB buffer. It covers repeated
partial reads and writes, read and write backpressure, exact EOF and the
first rejected byte, timed and cancelled writes, typed failures, explicit and
scope-exit descriptor release, and a regular file larger than 1 MiB. The
fixture includes one driving transfer and a second thread for issuing
cancellation. Windows rejects a final reparse point and reads in binary mode. [Installed fixture](../../tests/installed-byte-stream) ·
[Build workflow](../../workflows/build/assets/scripts/native-toolchain.sh)
