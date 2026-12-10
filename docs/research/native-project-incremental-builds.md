# Incremental native project builds

The CMake native object and executable helpers enumerate every indexed project
and library source as a build prerequisite. The object compiler resolves imports
during each build. Editing a body, an interface or an import can therefore
recompile directly. File addition, removal and renaming still regenerate the
CMake graph through its membership globs. A reference file or selected SDK
manifest can select different library roots and forces configuration. The build
still verifies source, descriptor and SDK digests before publication.

## Linux x86-64 qualification

Two CMake packages used identical compiler executables, LLVM 22 code generation,
GNU ld, and the same pinned link SDK. Only the installed
`PipeLangNativeExecutable.cmake` differed. A release executable imported two
project modules and a local source library through its pinned references file.
The trial started from an empty build tree. Each body edit changed the result
returned by the imported helper. The next edits renamed a public method and its
call site, then changed the import to an already indexed file. Each result was
executed and checked.

Times below cover `cmake --build <tree> --parallel 1` with warm filesystem
caches, measured with GNU time inside the verified Linux unit. Three trials
supply the no-op and body-edit medians. The other rows have one trial per
generator and configuration. Clean-build timing excludes initial configuration.

| Workload | Make before | Make after | Ninja before | Ninja after |
| --- | ---: | ---: | ---: | ---: |
| Clean | 0.56 s | 0.54 s | 0.52 s | 0.50 s |
| No-op | 0.04 s | 0.04 s | 0.01 s | 0.01 s |
| One-file body edit | 0.80 s | 0.54 s | 0.75 s | 0.51 s |
| Public interface edit | 0.80 s | 0.53 s | 0.75 s | 0.49 s |
| Import edit | 0.80 s | 0.54 s | 0.74 s | 0.50 s |
| Repinned library source | 0.79 s | 0.78 s | 0.75 s | 0.77 s |

Compiler receipts identified the avoided work. No-op builds launched zero
compiler processes. Body, public-interface and import edits previously ran the
SDK tool's `project-info` followed by the object compiler. Each now runs the
object compiler once. The library repin still runs both. Median body-edit
containment peaks on Make changed from 76,316,672 to 75,784,192 bytes. On Ninja
they changed from 76,746,752 to 75,870,208 bytes.

The candidate Make tree occupied 4,155,151 apparent bytes after the clean
build and after three body edits, with 23 files. The Ninja tree grew from
4,143,813 to 4,145,619 bytes with 14 files across the same edits. CMake and
Ninja own the generated build files and logs. This change adds no cache.

Both generators produced byte-identical executables from an incremental tree
and an independent clean tree after importing, moving, removing and restoring a
module. An invalid method call, a missing import, an invalid LLVM tool and an
unpinned library source preserved the last successfully linked executable.
Restoring the original tool and release profile reproduced the independent
executable. Repointing the library reference changed the watched root. Editing
the former root then produced a no-op, and repinning the new root rebuilt the
expected result.

Concurrent clean builds in two separate build directories produced identical
executables. Each used one build worker. The combined containment peak was
149,450,752 bytes with Make and 148,602,880 bytes with Ninja. This measures
independent builds. The compiler's internal scheduling is unchanged.

Terminating the contained process tree during object emission or linking
preserved the published executable. Retrying with the admitted toolchain
reproduced its bytes. A hard stop during linking left a private
`.pipelang-link-*` staging directory (10,128 apparent bytes in each generator).
Subsequent builds did not consume it. Repeated hard stops can accumulate such
directories. Cleanup across killed or concurrent publishers remains open.

## Reproduction and deadlines

The Linux `workflows/native.debug/config.yml` DockPipe workflow runs the
installed `native-cmake-executable` qualification. Its
`verify-cmake-native-executable.sh` script checks the generated application's
answer and captures `execve` traces across content, membership, pin and tool
changes. The body and import traces assert exactly one object compiler
invocation and zero configure-time project discovery invocations. For
timings, run the same edits without strace under the native containment unit.
Set `PIPELANG_COMPILER_PROFILE_DIR` to a fresh directory per edit to retain the
participating compiler receipts. Record `du -sb` and file count for the build
tree after each step.

The expanded qualification passed in 22.31 seconds on this host. The fixture
uses the native debug workflow's 900-second unit and 1,800-second job limits.
LLVM emission uses 30 seconds and the native link subprocess uses 45 seconds.
The change avoids an SDK invocation on selected builds and leaves these broader
bounds in place. The full qualification includes clean builds, deliberate
failures, toolchain verification and independent invocations. ARM64, macOS and
Windows incremental timings remain outstanding.
