# Installed SDK editor checks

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
