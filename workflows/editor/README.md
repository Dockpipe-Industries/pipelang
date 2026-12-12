# Installed SDK editor checks

Install the locked development tools from the repository root before
running the workflow. CI uses the same install with lifecycle scripts disabled.

```sh
npm ci --prefix tooling/vscode-extensions/pipelang-language-support --ignore-scripts --no-audit --no-fund
```

The TypeScript unit emits the extension, server and tests into a fresh
`editor/` directory under the proof. Compilation errors stop qualification.
The tests and VSIX use that output even if a local development build exists.

After the native DockPipe build on Linux, set
`PIPELANG_NATIVE_TOOLCHAIN_PROOF` to the completed build proof,
`PIPELANG_EDITOR_NODE` to an absolute Node executable, and
`PIPELANG_EDITOR_PROOF` to a fresh absolute proof directory. Run
`"$DOCKPIPE_BIN" --workflow-file workflows/editor/config.yml` with the pinned
DockPipe executable selected for the native build.

The workflow runs the extension and stdio server checks under native
containment. It selects the model compiler from the installed SDK and checks
the installed library manifest and source hashes before starting the editor
session. The session verifies hover, signature help, navigation and diagnostics
across clean load and edits.

## Packaged standalone qualification

For #53, also export the following before running the same workflow on Linux.

- `PIPELANG_EDITOR_MANIFEST_SHA256` selects the expected installed SDK manifest digest from the trusted build proof.
- `PIPELANG_EDITOR_VSCE` points to the absolute JavaScript entry script for `@vscode/vsce` (tested with 3.9.2).
- `PIPELANG_EDITOR_NVIM` points to the absolute Neovim binary (tested with 0.11.5). Supply `unzip` on the host.

The optional units package a local VSIX without fetching dependencies and
extract it under the fresh proof. Neovim runs with a clean configuration,
opens the copied two-module fixture and starts the extracted language server
over stdio. It checks the exact definition before and after introducing and
repairing an unsaved type error, then waits for normal server exit. The
workflow checks the candidate, server and source hashes again after the run.
Keep the job and unit outputs with the candidate. Nothing is published.

## Paired extension qualification

Add `PIPELANG_EDITOR_CODE` pointing at the VS Code desktop executable
(tested with `/usr/share/code/code`, version 1.150.0) and supply an X display
such as Xvfb. The optional final unit uses a fresh profile, home and extensions
directory under the proof. It starts the extension host in development mode
against the unmodified VSIX extraction. Only the disposable test process
disables the workspace trust prompt for the repository-owned fixture.

The test opens the same App.pipe, requests the Utility.Read definition via
VS Code, edits the buffer through TextEditor, observes diagnostics appear and
clear, and repeats navigation. It invokes the loaded extension's deactivation
hook and requires a single normal server exit. A forced termination fails the
test. See `vscode-result.json`, `candidate.sha256`, `job.output` and
`units/*.output` in the proof. This checks local packaging and execution,
without installing the VSIX into a user profile or testing Marketplace delivery.
