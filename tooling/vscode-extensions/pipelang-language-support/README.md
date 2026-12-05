# PipeLang Language Support

The extension provides PipeLang syntax highlighting, snippets, and a shared
language server for compiler-backed diagnostics, navigation, hover and signature
help. In a trusted workspace, set `pipelang.modelCompilerPath` to the installed
`pipelang-modelc` and `pipelang.sourceRoots` to the directories containing your
project and dependency sources. The server uses unsaved document text, cancels
stale requests and respects the configured time and output limits.

Run `npm test` in this directory for the extension and server tests. Use the
[editor workflow](../../../workflows/editor/README.md) to verify editor requests
with an installed SDK.

Dockpipe's workflow/package authoring extension is separately owned by Dockpipe.

`CHANGELOG.md` preserves historical language compatibility notes and their original
migration text. The current testing instructions are in this README; historical packaging paths
do not define dependencies.

## Debug native executables

Build a PipeLang executable with the native backend and the `debug` profile.
This extension enables breakpoints in `.pipe` files. Install the LLVM LLDB DAP
extension and make `lldb-dap` available on PATH, or set
`lldb-dap.executable-path` to its absolute path.

For a multi-file project with sources under `src`, add this to `.vscode/launch.json`
and set `program` to the executable your build produced.

```json
{
  "version": "0.2.0",
  "configurations": [
    {
      "name": "Debug PipeLang",
      "type": "lldb-dap",
      "request": "launch",
      "program": "${workspaceFolder}/build/bin/app",
      "cwd": "${workspaceFolder}",
      "sourceMap": [["project", "${workspaceFolder}/src"]]
    }
  ]
}
```

Set a breakpoint on an authored statement and start **Debug PipeLang**. Use the
actual `SOURCE_ROOT` directory in the source map. For a single-file build, map
`.` to the directory containing the source. Keep the PDB beside the Windows
executable and the dSYM beside the macOS executable when moving build outputs.
