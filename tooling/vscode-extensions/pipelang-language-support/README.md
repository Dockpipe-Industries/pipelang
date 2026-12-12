# PipeLang Language Support

The extension provides PipeLang syntax highlighting, snippets, and a shared
language server for compiler-backed diagnostics, navigation, hover and signature
help. In a trusted workspace, set `pipelang.modelCompilerPath` to the installed
`pipelang-modelc` and `pipelang.sourceRoots` to the directories containing your
project and dependency sources. The server uses unsaved document text, cancels
stale requests and respects the configured time and output limits.

## Development

The extension, standalone server and tests live in `src/` and compile with
strict TypeScript. From this directory, run `npm ci --ignore-scripts`, then
`npm test`. Use `npm run compile` before launching an extension development
host. The generated CommonJS files in this directory are ignored by Git.

The [editor workflow](../../../workflows/editor/README.md) compiles a fresh
copy in the proof directory and exercises the installed SDK. Its optional
VSIX contains the runtime JavaScript and editor assets. The extension host
loads `extension.js`. Other clients can run the extracted server with
`node language-server.js --stdio`. Neither requires TypeScript at runtime.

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
