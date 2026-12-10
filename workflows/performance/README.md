# Compiler performance

Use the same installed SDK and contained runner as native CI. The reporting
workflow records compiler phase timings, elapsed time, peak memory under the
host's measurement contract, and sizes of the files produced. An incomplete
workload is reported explicitly. In `PIPELANG_COMPILER_BENCHMARK_OUTPUT`,
`job.json` records job containment and `benchmark/receipt.json` summarizes the
results. The `benchmark/` directory also holds workload inputs, per-process
profiles and per-trial containment receipts.

## Run a baseline

Run the declared build using the checksum-locked DockPipe from
`dockpipe.lock.json`. Set `PIPELANG_NATIVE_TOOLCHAIN_PROOF` to a fresh absolute
path outside the checkout before building to choose the proof directory.

```sh
"$DOCKPIPE_BIN" --workflow-file workflows/build/config.yml
```

If the variable is unset, the build creates a temporary proof directory.
Take the parent of the SDK path printed on the `Native SDK:` line. On Unix,
`bin/native-current` points to that proof directory. On Windows,
`bin/native-current.json` records it.

Set `PIPELANG_NATIVE_TOOLCHAIN_PROOF` to the completed build's absolute
proof directory and `PIPELANG_COMPILER_BENCHMARK_OUTPUT` to a fresh absolute
output directory outside the checkout. Set `PIPELANG_COMPILER_BENCHMARK_REVISION`
and `PIPELANG_COMPILER_BENCHMARK_RUNNER_CLASS` to the measured revision and host
class. Invoke the reporting workflow with the same DockPipe.

```sh
"$DOCKPIPE_BIN" --workflow-file workflows/performance/config.yml
```

The default is three recorded samples per workload. Set
`PIPELANG_COMPILER_BENCHMARK_SAMPLES` for focused investigation. Choose a
different runner class for a physical Apple Silicon machine and a hosted
runner so their results use independent baselines.

For native executable cases, provide `PIPELANG_COMPILER_BENCHMARK_LLC`,
`PIPELANG_COMPILER_BENCHMARK_LINKER`, `PIPELANG_COMPILER_BENCHMARK_LINK_SDK`,
and `PIPELANG_COMPILER_BENCHMARK_LINK_SDK_SHA256`. Use existing staged link SDK
inputs for the host target. On macOS, also select the pinned sysroot, SDK
version, and `dsymutil` with the `MACOS_SYSROOT`, `MACOS_SDK_VERSION`,
and `DSYMUTIL` suffixes. For the optional cross-language comparison,
select any external tool by its absolute path and matching SHA-256. Use the
`PIPELANG_COMPILER_BENCHMARK_GO`, `PIPELANG_COMPILER_BENCHMARK_RUSTC`, or
`PIPELANG_COMPILER_BENCHMARK_CXX` variable with its matching `_SHA256`
variable. Rust and C++ can run independently. Use Go as the primary reference
when it is selected. Record linkage, profile, and cache conditions when
interpreting results.

For hosted baselines, select **Record compiler check timings and SDK bundle
sizes on hosted runners** when dispatching **Native PipeLang**. The
performance jobs reuse the native build archives on Linux x86-64 and ARM64,
Apple Silicon and Intel macOS, and Windows x86-64. The Apple Silicon
benchmark uses a hosted SDK producer even when the dispatch also selects
the physical M6 for qualification. The benchmark receipt records model-check
phase timings, memory, and installed SDK bytes. The uploaded
`ci-sdk-bundle-bytes.txt` records the size of the compressed CI transfer
archive, which also includes workflow executables. Native object and
executable workloads appear as unavailable until a host supplies the LLVM
and link inputs described above.

## Review an optimization

Compare repeated measurements from the same host class, profile and toolchain.
Evaluate the time to check, emit, or link alongside each produced artifact and
the retained and peak build footprint. Compare shipped binaries and debug
output separately. Explain material growth in the PR along with the measured
latency gain and any effect on SDK packaging and extraction.

Review all affected fixture, subprocess, containment and job deadlines.
Measure before and after on x86-64 and ARM64, including the modes and platforms
that share the deadline. Record the old and new values, normal variation and
remaining timeout headroom. Update performance thresholds and safety
timeouts independently.

After initial reporting establishes variance, review a budget file for each
runner class. Set `PIPELANG_COMPILER_BENCHMARK_BUDGETS` to apply it while
running the workflow. The budget file uses the schema below. The workload
identity fields must match a completed result in the receipt. Elapsed-time
budgets use the workload median. Disk, memory and artifact budgets use the
largest measured sample. Warmups stay in the receipt and are excluded from
these budgets. The numeric value below is an example.

```json
{
  "schema": "pipelang.compiler-benchmark-budgets.v1",
  "os": "linux",
  "architecture": "x86-64",
  "runner_class": "ubuntu-24.04",
  "limits": [
    {
      "id": "<workload ID>",
      "language": "pipelang",
      "phase": "<measured phase>",
      "profile": "<build profile>",
      "cache": "<cache condition>",
      "metric": "median_wall_ns",
      "max_value": 100000000
    }
  ]
}
```

To budget SDK size too, add an optional `sdk_limits` array. Use
`{"metric":"installed_bytes","max_value":100000000}` for expanded SDK contents
and `{"metric":"archive_bytes","max_value":20000000}` when the run measures an
archive selected by `PIPELANG_COMPILER_BENCHMARK_SDK_ARCHIVE`. Limits are in
bytes. The hosted build bundle also reports its own archive size separately
because it includes CI test executables.
