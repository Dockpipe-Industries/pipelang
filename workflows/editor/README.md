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
