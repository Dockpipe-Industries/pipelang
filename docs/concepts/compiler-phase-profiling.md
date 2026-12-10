# Compiler phase timing

Set `PIPELANG_COMPILER_PROFILE_DIR` to an existing absolute directory before
starting the installed compiler. Use a fresh directory for each trial. The
setting is inherited by child compiler processes. Each participating process
writes one JSON receipt when it returns, including after a diagnosed failure.
An unset or empty setting selects ordinary compilation.

Use a receipt directory and ancestors controlled by trusted principals.
Keep the path and directory entries under exclusive trusted control until
the compiler and its children exit. On POSIX, create the directory with mode
`0700`. Each compiler process pins its opened directory and publishes the
staged receipt by filename within that directory.

Windows resolves the receipt destination by pathname at publication time.
Owner-only file permissions protect the receipt contents after creation.

The compiler checks the selected directory before running the command. If it
cannot publish a receipt after the command returns, the process exits with
status 2 and reports the completed command's exit code on stderr. A command
that returned 0 may already have emitted its protocol response or published
its executable. Those outputs are retained. Treat the profiling trial as
failed even when its compiler output is usable.

For example, run this model check inside the normal containment unit.

```sh
mkdir -m 700 "$trial/phases"
PIPELANG_COMPILER_PROFILE_DIR="$trial/phases" "$sdk/bin/pipelang-modelc" < "$trial/request.json"
```

The `pipelang.compiler-phases.v1` receipt uses the following fields.

| Field | Measurement |
| --- | --- |
| `tool`, `pid`, `parent_pid` | Executable role and process identity. Windows reports a null parent PID. |
| `wall_ns` | Monotonic time from the profiling entry point through the command's return, before writing the receipt. Outer command timing includes OS launch, teardown and receipt publication. |
| `peak_memory_bytes`, `peak_memory_metric` | Peak resident set of this process on Linux/macOS or peak process commit on Windows. An unavailable OS reading gives null. The surrounding containment receipt measures the workload and its descendants under the platform's resource policy. |
| `exit_code`, `outcome` | Command exit code and `success`, `diagnostic` (completed model protocol response containing diagnostics), or `failure`. If the operating system kills a compiler before it returns, the enclosing trial owns its timeout or termination outcome. |
| `phases` | One entry per phase executed, with its `name`, `kind`, number of `calls`, inclusive elapsed `wall_ns` and exclusive `self_ns` summed across those calls. |

The model compiler measures startup, request verification, parsing, module
binding, normalization and type checking, and generated source emission where
selected. The SDK driver measures project/source-set discovery, SDK and input
verification, and the model compiler subprocess. The object compiler measures
the frontend, native lowering, LLVM IR emission, object compiler invocation,
linker invocation and macOS debug symbol invocation as applicable. The
`pipelang build` wrapper records its object compiler subprocess. The legacy
configuration frontend records parsing and checking, and the scalar export
driver records its parser and emitter subprocess.

Use `self_ns` for a non-overlapping breakdown within one process. For example,
module binding includes parsing. The parsing span's wall time has already been
deducted from the binding span's self time. The difference between process wall
time and the sum of all phase self times covers work outside named spans.
A phase with `kind: subprocess` measures the complete synchronous invocation,
including launch, protocol transfer and wait. Child-process receipts explain
time already present in the parent's subprocess span. LLVM and system linker
tools contribute subprocess spans only.

## Compiler deadlines

| Boundary | Deadline | Owner |
| --- | ---: | --- |
| Installed `pipelang build` invoking the object compiler | 120 s | `src/native/legacy-compiler/main.cpp` |
| SDK bindings invoking the model compiler, scalar compiler invoking the emitter | 45 s | `src/native/sdk-tools/bindings.cpp`, `src/native/scalar-compiler/main.cpp` |
| LLVM object emission, C interop object compiler | 30 s | `src/native/model-compiler/native-ir/ObjectMain.cpp`, `CInteropObject.cpp` |
| Linker, macOS symbol tool, installed profile contract child | 45 s (native process default) | `src/native/support/support.hpp` |
| SDK contract suite containment unit | 900 s | `workflows/build/assets/scripts/native-toolchain.sh`, `windows-common.ps1` |
| Platform build CI job | 150 min | `.github/workflows/ci-posix.yml`, `.github/workflows/ci-windows.yml` |

The instrumentation uses these existing deadlines. A timeout in a subprocess
may return a compiler failure receipt from the surviving driver. The outer
harness retains the exit status and diagnostic for classification.
