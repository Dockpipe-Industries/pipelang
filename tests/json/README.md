# Strict JSON generated-source contracts

This installed-SDK consumer imports the real checksum-pinned PipeLang.Json and
PipeLang.Testing libraries. `JsonSuite` registers 41 source table cases and one
ownership/cancellation case. Expected parse/encoding/number/resource outcomes,
missing/null distinctions, member enumeration, typed queries, large array/string
queries and handle lifetime assertions are authored `.pipe`. The source ownership fixture explicitly uses host-selected two-document Readers.
The native fixture
supplies arbitrary bytes, adapts the real JSON service to its generated host ABI,
invokes the source suite and checks results/leaks. It is not a native schema or
qualification-policy interpreter.

`json_native_contracts` additionally exercises repeated PMR exhaustion/reclamation,
small-arena begin failure, mid-parse cancellation, fragment caps and every hard
limit, default eight-document capacity, sixteen-document configured capacity and
shared aggregate reservations across Readers. Failed parse releases the tree
reservation immediately while preserving exact captured input until close. Run all three executables, including `json_maximum_input_contracts`. Source cases deliberately append small inputs byte by
byte, splitting every multibyte/escape/number token boundary; large cases use
64KiB chunks. A 4MiB exact input, >1MiB string and 8193-element array retain source
transport limits unchanged. A writer/serialization roundtrip is outside this read
slice and is not claimed.

Configure against an exact locally staged SDK under the repository's qualified
containment runner (heavy builds sequential):

```sh
cmake -S tests/json -B /absolute/proof/json -G Ninja \
  -DCMAKE_PREFIX_PATH=/absolute/exact-sdk
cmake --build /absolute/proof/json --target json_contracts json_native_contracts \
  json_maximum_input_contracts json_string_index_contracts json_string_index_source_contracts -j1
ctest --test-dir /absolute/proof/json --output-on-failure
```

Enable `PIPELANG_JSON_SANITIZERS=ON` to rebuild the native reader from the
selected SDK's manifest-bound sources and instrument the generated consumer.
The SDK exposes `PipeLangModel_JSON_READER_SOURCE_DIRECTORY`; no source checkout
or sibling dependency is used. Native parser instrumentation is required along
with consumer instrumentation. Source files and the pinned third-party header
are installed through `PipeLangJsonReaderSources` and hashed by the SDK manifest.

The ordinary Unix and Windows test workflows register `json_library` in fixture
selection and run normal/sanitizer variants. The owning workflow still runs its
other compiler oracles; a fixture selection is subset evidence, not a full-suite
claim. Linux enables LeakSanitizer; Windows/macOS follow their existing native
sanitizer policies.

Linux x64 qualification passes all42 authored tests, native resource/lifetime
checks and an exact4MiB/2,097,152-node flat-array traversal in both normal and full
ASan/UBSan/leak modes. Measured maximal workload peaks were about523MiB normal
and590MiB instrumented, within unchanged1GiB/800MiB unit policy. These are local
measurements, not throughput or native Windows/macOS/WASM acceptance. Installation
and publication remain separate from private selected-SDK qualification.

## Decoded-string index qualification

Two additional CMake/CTest targets pass on Linux x64 in normal and full reader
ASan/UBSan/LeakSanitizer configurations:

- `json_string_index_contracts` exercises the native owning primitive: 4096/4097,
  admission+1, duplicates at full capacity, decoded escapes/NUL/case/normalization,
  ascending/reversed/alternating AVL insertion with independently observed
  logarithmic comparison bounds, values above 1MiB, cancellation before/during a
  long common-prefix comparison, and a witness forbidding postcommit polling.
  It also covers deterministic no-fallback arena exhaustion both before and after
  prior entries, invalid/foreign/stale/mixed handles, empty documents, repeated
  independent-arena cycles, document close/destruction and aggregate reservation
  failure across Readers followed by recovery.
- `json_string_index_source_contracts` instantiates the actual generated optional
  interface with `StringIndexAdapter` sharing a `ReaderAdapter`. Authored source
  owns selection, equality assertions, typed genuine cancellation and token-free
  close. The native fixture invokes 4097 separate public source calls; this proves
  ABI forwarding/storage, not a single authored traversal or a larger per-call
  execution budget. A whole authored large-input traversal with a selected finite
  execution-segment profile is a separate required consumer proof.

Build/run these targets in addition to the three existing JSON executables in
both normal and `PIPELANG_JSON_SANITIZERS=ON` configurations against a freshly
manifest-bound installed SDK. One authored large traversal, maximal-index/tree
coexistence and native Windows/macOS acceptance remain pending. Existing maximal
numeric-array reader proof is independent of maximal index acceptance.

## Linux execution and resource budgets

The isolated installed Linux JSON workflow assigns a CTest deadline to every
registered executable. The Linux native runtime shard uses the same deadlines
for the six JSON executables it runs directly. Each lane retains its existing
build watchdogs and job deadline. The isolated workflow records configuration
and source-to-C++ generation separately from the serial C++ build and CTest run.
The normal and sanitizer lanes retain their existing fixture selection and tracing
policy.

The table gives the slowest healthy execution in seconds across two published
CI runs, followed by the deadline. The normal ceiling covers the observed maximum on
both Linux architectures. The sanitizer ceilings allow for the slower ARM64
resource profile. Minimums give short executables startup and scheduling
headroom. The longest deadline uses approximately 50% headroom.
[Dev baseline](https://github.com/Dockpipe-Industries/pipelang/actions/runs/46816099884),
[Dependabot run](https://github.com/Dockpipe-Industries/pipelang/actions/runs/46830252680).

| Contract | Linux normal observed / deadline | x64 sanitizer observed / deadline | ARM64 sanitizer observed / deadline |
| --- | ---: | ---: | ---: |
| Generated JSON source suite | 0.71 / 3 | 3.56 / 8 | 77.12 / 120 |
| Generated typed codec | <0.01 / 3 | 0.07 / 3 | 0.81 / 5 |
| Native reader | 0.01 / 3 | 0.12 / 3 | 12.75 / 25 |
| Exact maximum input | 0.45 / 3 | 2.71 / 8 | 219.54 / 330 |
| Native string index | 0.05 / 3 | 0.39 / 3 | 55.86 / 90 |
| Generated string index | 0.05 / 3 | 0.27 / 3 | 3.06 / 8 |
| Native renderer | 0.08 / 3 | 0.46 / 3 | 23.35 / 40 |
| Generated renderer, native/source writer, native/source wire | ≤0.02 / 3 | ≤0.10 / 3 | ≤0.11 / 5 |

The contained Linux JSON proof has sampled peak and retained disk ceilings of
384 MiB in normal mode and 2 GiB in sanitizer mode. The earlier job receipts
sampled up to 259 MiB and 1,410 MiB on the two architectures. Keep the independent
8 GiB containment cap. Peak disk is the maximum of the containment runner's
initial, periodic and workload-exit allocation samples. Retained disk is the
allocated size after the job.
The cgroup account also reports peak memory for generation, build and tests.

The Linux x64 normal workflow enables a resource regression test against its
installed release SDK. On an Intel i9-10900K with GCC 11.4.0, five optimized
runs measured 10.7–11.2 ms for 100 pinned NET-201 document lifetimes, 31.2–31.5 ms
for eight renders of a 4 MiB ASCII string, 33,132–33,356 KiB peak RSS and
3,932–3,940 KiB post-cleanup RSS. The corresponding limits are 300 ms, 125 ms,
48 MiB and 32 MiB, with zero remaining reader reservations. The original reader
took 1,141 ms for those document lifetimes and failed the new runtime gate.
Change ceilings in the owning harness with matched healthy measurements for the
affected architectures and modes. Preserve the previous measurements and state
the reason for the change in review.

The five-process matched native benchmark below used GCC 11.4.0,
PipeLang's Release reader archive, an `-O2` benchmark driver and CPU affinity
to one x64 core. Durations are median milliseconds per input, before → after.
Reader setup includes append. Writer time uses a separate structural write
workload. The peak column reports process RSS rather than arena reservation
limits.

| Input | Setup | Parse | Render | Write | Reader cleanup | Peak RSS (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Pinned NET-201 control, 8,784 bytes | 9.368 → 0.004 | 0.112 → 0.099 | 0.051 → 0.026 | 0.010 → 0.007 | 1.895 → 0.009 | 35.5 → 3.6 |
| 100,000 zeros, 200,002 bytes | 9.633 → 0.041 | 8.168 → 12.547 | 3.028 → 3.212 | 34.378 → 33.567 | 3.213 → 2.674 | 35.7 → 24.0 |
| 2,097,151 zeros, 4 MiB | 161.301 → 1.148 | 169.082 → 270.155 | 62.567 → 64.789 | 34.408 → 33.600 | 71.950 → 63.583 | 523.3 → 432.7 |
| One ASCII string, 4 MiB | 10.129 → 0.521 | 29.023 → 28.598 | 26.206 → 4.524 | 14.018 → 14.125 | 1.957 → 0.264 | 58.2 → 30.3 |

Large node-heavy parses now fault in arena pages as nodes are initialized.
Combined setup, parse and reader cleanup fell from 21.0 to 15.3 ms on the
100,000-zero array and from 402 to 335 ms at the 4 MiB numeric boundary.
The reader still reserves 36 MiB at default limits and 516 MiB at the maximal
array limits. RSS after cleanup stayed within 0.1 MiB of baseline on every
input. The benchmark precedes installed-SDK validation and supplies Linux x64
measurements only.

The grouped native allocation counts and requested bytes were unchanged in
one matched instrumented repeat for each workload. The 100 NET-201 iterations
requested 3,776,610,172 bytes in 13,511 allocations. This counts the directly
linked C++ `new` and `new[]` paths, including aligned requests, across all
phases. The savings come from avoiding unnecessary writes to reserved pages
and copying contiguous render bytes in chunks.

### Generated codec

The same installed model compiler and generated C++ were used with the original
and optimized reader archives. The optimized archive from the native benchmark
was byte-for-byte identical to the installed one. Each measurement is the
median of five process runs with the same GCC 11.4 toolchain. The input is the
canonical Hello record. The larger cases fill the role field with ASCII text.
The 1 MiB case reaches the reader's maximum append fragment size.

| Input bytes | Native parse, µs | Typed decode, µs | Typed encode, µs | DTO/output cleanup, µs | Peak RSS, KiB |
| --- | ---: | ---: | ---: | ---: | ---: |
| 73 | 1.38 → 1.24 | 10.90 → 9.31 | 4.70 → 4.63 | 0.060 → 0.059 | 3,832 → 3,704 |
| 131,072 | 780 → 700 | 1,063 → 954 | 787 → 712 | 0.159 → 0.159 | 6,004 → 5,676 |
| 1,048,576 | 6,461 → 5,757 | 9,713 → 8,550 | 6,949 → 6,298 | 0.237 → 0.253 | 22,232 → 18,072 |

Parse is timed separately on the same input through the same installed reader
adapter. Typed decode includes reader setup, parse, typed validation and
document close. Cleanup measures destruction of the decoded result and output
buffer separately. Each call leaves zero reader reservations. A 4,096-element
typed list encountered the existing source evaluation budget. The throughput
sample uses the successful text cases at the existing limits.

### Linux GCC sanitizer build

The JSON sanitizer build uses GCC level 1 debug information on Linux. It
retains function and source line information for sanitizer stack traces, with
ASan, UBSan and frame pointers enabled. Level 1 omits local variable debug
records. [GCC debugging options](https://gcc.gnu.org/onlinedocs/gcc-11.3.0/gcc/Debugging-Options.html).

On Linux x86-64 the generated model partitions use GCC `-Og` in sanitizer
builds to limit compiler work on generated calls. The reader and contract
drivers retain `-O1`. All partitions retain ASan, UBSan, frame pointers and
line information. Normal builds and execution deadlines are unchanged.

A matched x64 GCC 11.4 compile of `TypedCodecContracts.cpp` measured 11.27 s
and 486 MiB peak cgroup memory at level 2, and 6.88 s and 444 MiB at level 1.
The resulting objects were 9.4 MiB and 5.1 MiB. This measurement isolates one
consumer translation unit. The initial full-debug build was stopped after
eight minutes while building the generated model partitions. The workload
cgroup recorded 3,530 `memory.high` events and zero OOM kills.

### Installed Linux x64 qualification

| Mode | Configuration | PipeLang generation | C++ build | Test unit | Peak build cgroup memory | Sampled peak / retained proof disk | CTests passed |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Normal | 0.74 s | 0.92 s | 136.05 s | 0.58 s | 459 MiB | 226 / 226 MiB | 13 |
| ASan/UBSan | 0.72 s | 0.90 s | 520.44 s | 2.86 s | 700 MiB | 1,190 / 1,081 MiB | 12 |

Both runs verified the installed SDK before and after testing. The six direct
native shard JSON commands also passed in both modes. Their normal execution
traces passed the existing audits. Forced CTest and direct-unit timeouts both
failed with the workload, platform, mode, elapsed time and maximum.

### Reproduce the matched profile

After a successful installed normal JSON workflow, set
`PIPELANG_JSON_BASELINE_SOURCE` to a checkout of the comparison revision with
the same public JSON headers. Keep the installed toolchain and normal JSON
proof settings. Set `PIPELANG_JSON_PROFILE_PROOF` to a fresh absolute path
outside the source tree, then run
`"$DOCKPIPE_BIN" --workflow-file workflows/test/json-profile.config.yml`.
The baseline archive is compiled with the same release toolchain. Both codec
drivers link one generated C++ archive from the installed normal build.
Each sample runs five times, alternating which version runs first. The
`profile.txt` report identifies the Git revisions, toolchain and fixture and
archive digests beside the timing and process memory measurements. The normal
hosted ARM64 JSON job runs this comparison for pull requests that change the
reader or writer sources and preserve the public JSON headers.

### Hosted Linux ARM64 measurements

A four-vCPU Ubuntu 24.04 ARM64 runner with Neoverse-N2 cores and GCC 13.3
compared `8e866c4` with merge tree `0dd593a`. Both versions used the same
installed codec implementation and fixture inputs. The archive comparison
completed five process runs per version for each workload. [ARM64 job](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332/job/143902823117).

Durations are median milliseconds per input, before → after.

| Native input | Setup | Parse | Render | Write | Reader cleanup | Peak RSS (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| NET-201 control, 8,784 bytes | 7.710 → 0.003 | 0.087 → 0.098 | 0.039 → 0.021 | 0.007 → 0.006 | 1.918 → 0.010 | 35.2 → 3.3 |
| 100,000 zeros, 200,002 bytes | 8.294 → 0.047 | 5.697 → 11.313 | 1.345 → 1.369 | 27.298 → 27.672 | 2.769 → 2.228 | 35.6 → 23.7 |
| 2,097,151 zeros, 4 MiB | 145.227 → 1.005 | 125.856 → 238.178 | 33.850 → 36.198 | 26.980 → 27.666 | 55.640 → 48.593 | 523.2 → 432.6 |
| One ASCII string, 4 MiB | 8.919 → 0.316 | 31.139 → 32.393 | 17.518 → 4.090 | 10.028 → 10.042 | 2.016 → 0.310 | 57.9 → 29.9 |

At the numeric-array boundary, the sum of the median setup, parse and cleanup
times improved from 327 to 288 ms. Moving the arena's page faults into parsing
accounts for longer parse times on the large node-heavy inputs. Post-cleanup RSS
changed by at most 8 KiB across the four native workloads.

| Typed Hello input | Native parse (µs) | Typed decode (µs) | Typed encode (µs) | DTO/output cleanup (µs) | Peak RSS (KiB) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 73 bytes | 1.15 → 1.15 | 6.26 → 5.41 | 2.83 → 2.79 | 0.050 → 0.048 | 3,556 → 3,428 |
| 131,072 bytes | 892 → 851 | 1,019 → 979 | 409 → 413 | 0.179 → 0.173 | 5,680 → 5,424 |
| 1,048,576 bytes | 6,824 → 6,828 | 8,398 → 7,943 | 3,389 → 3,399 | 0.433 → 0.417 | 21,908 → 17,812 |

The installed normal ARM64 workflow passed all 12 registered tests. Source
generation took 0.93 s, C++ compilation took 263.94 s and the test unit took
0.46 s. The C++ build unit peaked at 616 MiB of cgroup memory. Sampled peak and
retained proof disk were about 259 MiB each.

The hosted ARM64 ASan/UBSan workflow also passed all 12 tests. Source
generation took 1.09 s, C++ compilation took 750.75 s and the test unit took
377.62 s. The maximum-input test took 218.10 s within its 330 s deadline.
The C++ build unit peaked at 702 MiB of cgroup memory. Sampled peak and
retained proof disk were 984 MiB and 903 MiB respectively. [ARM64 sanitizer job](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332/job/143902823048).

The broader Linux ARM64 `libraries-runtime` shard also passed in 35m15s,
including its directly launched JSON contracts and execution audits.
[ARM64 libraries-runtime job](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332/job/143902822991).

When hosted normal ARM64 CI runs the matched profile, it checks the largest
result from the five installed runs for each budget. The two calibration runs
used Ubuntu 24.04, Neoverse-N2 and GCC 13.3. Timings are per-input means
reported by the benchmark process. Peak and post-cleanup RSS use KiB.

| Workload and metric | Highest observed | Maximum |
| --- | ---: | ---: |
| 4 MiB ASCII string, render time | 4,101 µs | 6,500 µs |
| 4 MiB ASCII string, peak RSS | 30,624 KiB | 45,056 KiB |
| 4 MiB ASCII string, post-cleanup RSS | 15,712 KiB | 24,576 KiB |
| 4 MiB numeric array, peak RSS | 442,948 KiB | 491,520 KiB |
| 1 MiB generated Hello codec, decode time | 8,150 µs | 14,000 µs |
| 1 MiB generated Hello codec, peak RSS | 17,812 KiB | 20,480 KiB |

Replaying the paired baseline reports through these ceilings fails on ASCII
rendering, numeric-array peak RSS and generated-codec peak RSS. CI exposes
the measured value and maximum and retains the raw report when a budget fails.
[First ARM64 measurement](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332),
[repeat ARM64 measurement](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47010966719).

A third hosted report on PR head `24f76e7` passed all six ceilings when replayed
through the budget checker. Median 4 MiB rendering was 17.492 → 4.098 ms, and
median 1 MiB generated decode was 8.576 → 8.002 ms. The largest installed
render and decode samples were 4.184 and 8.423 ms, respectively.
[Third ARM64 measurement](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47019578690/job/143965768258).
