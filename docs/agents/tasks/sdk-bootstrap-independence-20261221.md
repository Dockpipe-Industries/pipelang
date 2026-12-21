# Restore independent PipeLang SDK builds

Open corrective story · 2026-12-21 · PipeLang #300–303, observed at `6164678e`

As a PipeLang user I need to build the SDK and use its package manager
without first acquiring a DockPipe release, another PipeLang SDK or any
packages that need that SDK to build. A consumer can point the installed
tool at an official or custom registry.

## What went wrong

We treated missing CI inputs as a distribution problem and put downstream
dependencies on the SDK install path. We then encoded the workaround in
agent guidance. Tests checked the supplied bytes and exercised a relocated
client after installation. Neither check proved that a clean build could
produce that client independently.

| Path at the audited revision | Effect |
| --- | --- |
| `2985eaa` in `sdk/pipeview/model/CMakeLists.txt` and `InstallPackageClient.cmake.in` | Normal Linux x64 installation runs the client installer. Its full mode requires external references and a provider. The bootstrap-only mode refuses network operations. |
| `fc63ae7`, `5c87801`, `637ff89` in the package inputs action and staging scripts | CI assembles or retrieves PipeServe, its native client, S3 and a provider through a separate descriptor and archive path. Both downstream projects use PipeLang SDKs. Pinning older SDKs hides the cycle between projects. |
| `c338aaf` in `tooling/bootstrap-dockpipe.cmake` | Workflow setup also relies on a staged CLI candidate. This is a separate orchestration dependency. |

The compiler can build from source with the native toolchain. The failing
boundary is the default SDK install and its CI prerequisites. Calling an
install offline after downloading an archive in a preceding job obscures
that dependency. Changing the bucket or generating a new digest preserves it.

## Required direction

- Keep package resolution, signed metadata, JSON manifests and locks,
  verification and caching in the shipped PipeLang library and CLI.
- Share the lowest necessary HTTP and TLS capabilities below consumers.
  Keep PipeServe and S3 usable by downstream tools. Keep publication
  support separate from ordinary restore and preserve its public contract.
  Avoid a second HTTP implementation or embedding a publisher in the compiler.
- Keep DockPipe as an external workflow runner where required. Its own
  publishers consume PipeLang. The SDK must never acquire DockPipe to
  install or run. Keep credentials and release candidates out of bootstrap.
- Retire the custom package archive path and its regeneration instructions.
  Preserve integrity checks on legitimate inputs. Do not refresh the
  0.1.1 bundle or substitute a 0.1.2 bundle.

## Evidence required before review

1. Trace each new input through PR, dev and release workflows, including
   preparation jobs, caches and install hooks. Record its owner and why it
   belongs upstream. Reject reverse dependencies before requesting review.
2. Add a required regression check using a clean source tree, documented
   platform tools, empty caches, no sibling projects, prior SDK, credentials
   or network. Build and install the default SDK. Verify its final manifest.
   Demonstrate that the check catches the old dependency.
3. Relocate the result without DockPipe. Compile a consumer and exercise the
   shipped CLI against a disposable local HTTPS registry. Verify cold and
   locked offline restore, signature and hash rejection, trust failures and
   cache corruption. A bootstrap-only executable cannot satisfy this check.
4. Prove downstream publishing still works with isolated fixtures. Preserve
   conditional writes, readback, retry, cancellation and stale-write rejection.
   Record targets actually exercised and gaps. Run the affected checks together
   before updating the existing drafts. A green hosted run alone cannot close
   this story.

## Local execution evidence

- 2026-12-21, Linux x64, 6164678e. A clean git archive in a fresh
  network-disabled container with four CPUs and 8 GiB built the Release
  compiler and native object runtime. Default CMake install exited 1 at
  install-package-client.sh line 69, missing PIPELANG_PACKAGE_REFERENCES.
- The same Linux x64 configuration passed from a fresh source-only copy
  with the repair applied. The rerun used the stack-pinned DockPipe CLI
  outside Docker and produced a byte-identical final manifest. Inside,
  `test-independent-sdk.sh` checked for loopback only and absence of both
  CLIs, created an empty home, configured Release with
  `PIPELANG_BUILD_NATIVE_OBJECT_PROOF=ON` (the workflow default), built,
  installed, moved the prefix and ran `pipelang-sdk-tool verify`.
  The v1 manifest (SDK 0.1.0) had SHA-256
  `901f6e31ee3ba05f75f84418436b1c6db177dc3ab1c05482362a4a2d05dce506`.
  Its package executable matched the recorded size and digest.
- `test-installed-packages.sh` and `test-lock` passed including the signed
  custom registry, cold and warm compiled consumers, offline miss, lock
  mismatch, symlink, contention and corrupt cache cases.
- `test-network.sh` passed against that relocated SDK with the locally
  compiled test TLS provider, curl 7.81.0 with libcurl 8.5.0 and no external
  network. The test image lacked the curl CLI so the network test mounted
  the platform executable read-only. It ran cache, admission and resolution
  tests, signed HTTPS add and restore, wrong signature, changed blob, bad CA,
  mirror denial and failover, warm offline restore, conditional creation,
  dropped PUT response, identical retry, readback, competing head and
  cancellation while connected. No private transfer directory remained.
- The native CI contract script, ShellCheck on the new package scripts and
  installer, and stack-pinned DockPipe validation for build, check, test,
  release, installed TLS, independent SDK, packages and packages.publish passed.

## Input ownership and remaining coverage

PR and dev Linux x64 jobs and the manual release job run the independent
workflow before normal build and packaging. The external runner retains
the stack pin `0.6.50-staging.cli.shaacbc318f822f`. All events fetch the
candidate executable by digest independently of GitHub release publication.
An explicit local archive must match the archive pin before extraction.
Both paths verify executable size, SHA-256 and version.
Docker builds the tool image from a pinned Ubuntu base and distribution packages.
Only the source archive and a fresh output directory enter the SDK build.
No previous job's SDK, dependency cache, staged candidate or credentials
are supplied. The installer imports the new SDK's libraries and CMake
regenerates the manifest after adding the CLI. The test peer builds with
the TLS workflow's pinned OpenSSL source after installation. curl provides
HTTP, TLS and SigV4 at run time. PipeLang retains registry and write policy.

Local tests used the existing Ubuntu tool image and separate isolated
DockPipe invocations for the modified working files. The committed-tree
Docker wrapper, hosted CI, full platform suites, live R2 signatures and
non-Linux execution remain unverified. The disposable peer checks request
shape and object semantics only. It cannot verify AWS signature validity.

## Trusted operator checks

The stack runner executed both workflows in network-disabled Linux x64
containers. The operator was compiled with the independently built SDK.
Only the separate compatibility rehearsal used the older SDK manifest
pinned by `tooling/packages/libraries.json`. Neither that SDK nor DockPipe
was mounted in the disconnected SDK build.

- All 11 `workflows/packages/config.yml` steps passed, including descriptor
  comparison, cache, admission, resolution, lock, consumer and both channel
  rehearsals with disposable keys and the offline storage test double.
- `workflows/packages.publish/config.yml` rejected a mismatched operator
  SHA-256. With the verified operator, stage preserved both current pointers.
  Local publish advanced both and matched the admin head. The new indexes
  matched byte for byte and OpenSSL verified the signature. All writes
  stayed in temporary local trees. No remote release or publication ran.

## Runner acquisition regression

The manual release invocation failed with HTTP 404 while the PR succeeded
on the same lock. The GitHub release tag was unavailable. Candidate selection
now follows the lock regardless of the event. With the same Linux x64 lock,
manual dispatch, staging and master pushes, PR, merge group and local CMake
invocations all produced the exact executable extracted from the verified
offline archive. A truncated archive was rejected. All five hosted binaries
matched their locked sizes and SHA-256 digests. Only Linux x64 was executed
locally. No release workflow was dispatched.
