# Fixed-length credential digest comparison

## Consumer

DockPipe MCP #11 moves request handling into an async PipeServe application.
The existing bearer verifier hashes a validated authorization value and uses
OpenSSL CRYPTO_memcmp on two fixed-length digests. The standalone PipeLang
crypto source library at 8fcbea2123c8e4a95fd9980051dfc0c9b06dc0f8 exposes
SHA-256 hashing and streaming. Its descriptor does not expose a provider-backed
constant-time equality operation. No matching PipeLang issue was found in the
2026-12-21 GitHub issue search.

## Required behavior

Expose a typed comparison for equal-size credential digests through the owning
crypto provider. Use a maintained constant-time implementation. Keep token
syntax, caller roles and failure responses in the application. Avoid sending
raw credentials to a logger, to a tool process or into a diagnostic. Reject
invalid digest sizes before comparison and propagate cancellation or provider
failure separately from a mismatch. The comparison must be callable from
an async handler without blocking the application thread.

Qualify equal and unequal results, length errors, a cancelled call, failure
and subsequent recovery against the installed provider. Verify that the
provider operation is the one linked into each supported target. Timing
observations alone cannot establish constant-time behavior. Preserve the MCP
negative credential and peer controls through the migration.

## Local candidate

The standalone library now offers asynchronous one-shot hashing. The
optional comparison provider lives under `modules/crypto-stream/comparison`.
Its Linux x64 qualification workflow is `workflows/crypto.comparison/config.yml`.
The caller selects it explicitly. Keep both descriptors independently pinned
and validate the selected dependency set with each TLS provider before release.
The MCP consumer still needs an independently published input before cutover.
