# Installed standalone docs renderer

This workflow verifies [PipeLang #86](https://github.com/Dockpipe-Industries/pipelang/issues/86)
using the bounded file operations from [PipeLang #87](https://github.com/Dockpipe-Industries/pipelang/issues/87).
It builds a clean two-module consumer with the installed default `pipelang build`.
The executable accepts an explicit Markdown input path and an explicit HTML
destination. It reads up to 4096 bytes and atomically publishes up to 32768
bytes. The renderer accepts level-one headings, single-line paragraphs and bare
code fences. It escapes HTML special characters in text and code.

[consumer.sha256](assets/consumer.sha256) pins the Markdown, malformed fixture,
source files and independent HTML oracle. The [oracle](assets/consumer/expected.html)
contains 166 bytes, including its last LF. Its SHA-256 is
`7efba08934d20f007b33492ed4f9c33a1731bc099b57136ce5d9785378daaac1`.
The original argument-based baseline is recorded in #86.

## Run from a clean checkout

Use the absolute DockPipe binary selected by the repository lock. Run
`workflows/build/config.yml` to build the SDK for the current Linux host.
The [validation guidance](../../docs/agents/core/validation.md) describes that
workflow and its output paths. Supply these values for the smoke run.

| Variable | Value |
| --- | --- |
| `PIPELANG_DOCS_PROOF` | Fresh absolute proof directory outside the checkout |
| `PIPELANG_DOCS_SDK` | Absolute installed SDK prefix |
| `PIPELANG_DOCS_SDK_SHA256` | SHA-256 of the installed SDK manifest |
| `PIPELANG_DOCS_CXX_RECEIPT` | Absolute path to the SDK build's `build/native-app-runtime-compiler` file |
| `PIPELANG_DOCS_LLC`, `PIPELANG_DOCS_LINKER` | Absolute LLVM `llc` and GNU linker paths |
| `PIPELANG_DOCS_LLC_SHA256`, `PIPELANG_DOCS_LINKER_SHA256` | SHA-256 of each tool |
| `PIPELANG_NATIVE_RUNNER`, `PIPELANG_NATIVE_RUNNER_SHA256` | Absolute executable and digest for the qualified native containment runner |

```sh
"$DOCKPIPE_BIN" --workflow-file "$PWD/workflows/docs-render-smoke/config.yml" --workdir "$PWD"
```

The workflow selects the Linux x64 or ARM64 target from the host architecture.
Within the native containment limits, it verifies the SDK and fixture pins,
stages the host's link SDK and checks that the default standalone build invokes
the object compiler, `llc` and linker. It publishes HTML twice and compares each
file to the byte oracle. It checks missing input, malformed Markdown, a missing
destination parent, and a failed rename onto a directory. Each failure leaves
the original HTML intact.

The same workflow exercises normal and ASan/UBSan runtime probes. The probes
cover exact-limit binary and empty output, early admission failures, short
writes followed by failure, injected rename and cleanup errors, cancellation
before publication and immediately after a successful rename, descriptor
closure, and staging removal.

## Preview handoff

Use `published.html` from the proof root. `html-bytes.txt` and `html.sha256` report
the size and digest of both runs. `tool-versions.txt`, `sdk-and-tools.sha256`,
`link-sdk.sha256`, `commands.log`, and `verify.json` identify the source, SDK,
compiler and host target and preserve the reproduction commands. Link the
architecture receipts from [PipeLang #86](https://github.com/Dockpipe-Industries/pipelang/issues/86)
and supply the verified artifact and SDK identities to the
[PipeServe preview smoke test](https://github.com/Dockpipe-Industries/pipeserve/issues/12).
