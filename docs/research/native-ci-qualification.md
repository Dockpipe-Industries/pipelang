# Native CI qualification

## What can be reused

Only Linux pull requests targeting `dev` consult prior results. The lookup
requires a successful `ci.yml` push of the exact base commit in the same
repository, the matching run attempt and a unique unexpired proof artifact.
Only protected `dev` pushes retain proofs. A failed lookup runs fresh.
PR output is never a producer. The seven-day retention limit bounds reuse.
Pushes, merge groups, manual qualification and promotions never read proofs.

The input SHA-256 covers the tracked tree and file contents, installed SDK,
test binaries, DockPipe, host image and packages, architecture, compiler,
linker, CMake, paths, resource profile, mode and selected shard. Unknown
paths invalidate every key. Only independent POSIX drivers and the dedicated
test directories below are excluded from other jobs. Keep this ownership
list and the routing tests in sync when adding an import or consumer.

| Inputs | Linux jobs that consume them |
| --- | --- |
| Common runtime, compiler, workflow, SDK or toolchain | All |
| Compiler driver | All three compiler jobs |
| Models, flow or async driver | Corresponding compiler job |
| Libraries driver | Both library jobs |
| Direct JSON driver | Libraries JSON |
| `tests/json` | Libraries JSON and both installed JSON modes |
| `tests/testing`, `tests/testing-async` | Libraries core |
| Language, extended or project driver | Corresponding shard |

A matching native result covers only the shard's DockPipe test step.
Build, repository checks, editor, TLS, packaging and relocation retain their
own gates. For JSON, the GitHub artifact name pins a second SHA-256 of the
binary archive. The runner verifies it before admission and inside the
contained job. The extracted set must exactly match fresh CMake targets and
CTest commands. Changed binaries, modes and inventory cannot pass as a hit.
The normal and sanitizer runs keep separate outputs and resource budgets.

## Measuring a change

Run `bash workflows/check/assets/scripts/native-ci-contracts.sh` from the root
on Linux. For native measurements use the locked DockPipe build and test
workflows, a fresh proof directory per shard, and the same SDK and resource
profile. The timing report measures contained units in seconds. It excludes
runner queues, downloads, unrelated installation work and job startup.

The Linux budget gate checks fresh toolchain, compiler and library reports.
Eight hosted build reports measured 786–1193 s on ARM64 and 717–1176 s on
x64. Caps of 1680 and 1740 s accommodate cold runs. Fixture ceilings in
`native-budget.awk` allow headroom above the observed split maxima. The async job has a separate
ceiling because it uses the more conservative GNU compiler profile on x64.
Missing receipts, duplicate units and incomplete inventories fail. These
ceilings supplement existing per-unit deadlines and memory limits.

Twenty-two historical shard reports produced 55 partitions. All passed the
budget gate. The ten ARM64 reports cover five compiler and five library
runs. The twelve x64 reports cover six compiler and six library runs.
The table shows representative reports from this set.
The model, flow and async jobs retain 14, 18 and 4 fixtures respectively,
each in both modes. The last column shows the largest measured partition,
assuming concurrent slots. The original x64 reports used the system compiler
profile, so their async times do not predict the new GNU profile.
These projections require two additional concurrent jobs per Linux matrix
entry. Queuing and setup affect elapsed time.

| Platform and report | Original seconds | Longest partition seconds |
| --- | ---: | ---: |
| ARM64 compiler 16730120232 | 2599 | 1208 |
| ARM64 compiler 17304361690 | 2699 | 1227 |
| ARM64 compiler 17323536776 | 2395 | 1116 |
| ARM64 compiler 17324063057 | 2860 | 1321 |
| ARM64 compiler 17333898643 (#285) | 2656 | 1248 |
| ARM64 libraries 17324180723 | 2116 | 1229 |
| x64 compiler 17322369217 | 1555 | 720 |
| x64 libraries 17323220604 | 1145 | 615 |

To replay a previous compiler CSV, repeat with `compiler-flow` and
`compiler-async`. For a libraries
CSV use `libraries-core` and `libraries-json`. Set the architecture to the
one in the report.

```sh
shard=compiler-models
scripts=workflows/test/assets/scripts
awk -v shard="$shard" -f "$scripts/replay-native-timings.awk" original.csv |
    awk -v arch=aarch64 -v shard="$shard" -f "$scripts/native-budget.awk"
```

On Linux x64 with GCC 11.4, the clean model compiler built in 123.23 s
with one worker. Two workers stalled under the same 700 MiB memory high
watermark and 1 GiB limit. The trial was cancelled at 365.25 s with 252 s
of memory pressure. Keep a single worker within each contained unit.

## Local Linux x64 qualification

DockPipe 0.6.33 measured 1113.33 s of contained work in a clean toolchain
build (1740 s budget). The linked runtime experiment took 1161.61 s for
the original 18 models including setup, over the previous 1140 s budget.
Retain header-only coverage. The async finally fixture stalled for more
than 453 s before cancellation with system defaults and took 54 s with
conservative GCC garbage collection. All four async fixtures passed with
that profile in both header-only and linked trials.

The original aggregate selectors remain available. To measure split jobs
against one SDK, isolate each job's test proof directory and set separate
`PIPELANG_NATIVE_COMPAT_PROOF` and `PIPELANG_NATIVE_CONTAINMENT_PROOF`
paths. Five concurrent workflows passed their functional checks. Their
combined inventories matched the original fixtures, sanitizer runs and
audits with four additional compiler probes. Applying hosted time limits
locally flagged both library jobs.

| Linux x64 job | Five concurrent jobs (s) | Budget (s) |
| --- | ---: | ---: |
| compiler-models | 804.73 | 810 |
| compiler-flow | 955.35 | 960 |
| compiler-async | 522.37 | 660 |
| libraries-core | 914.93 | 840 |
| libraries-json | 730.18 | 720 |

Repeating just the two library jobs concurrently with identical unit
inventories reduced JSON to 696.17 s and core to 882.72 s. Core still
exceeded its budget by 42.72 s. Lower contention alone did not resolve
the overrun. The thresholds remain unchanged.

For the installed JSON suite, normal mode measured 210.90 s fresh and
4.50 s median with verified binaries. Sanitizer mode measured 644.87 s
fresh and 7.65 s median with verified binaries. Each mode had one cold
run and three local hits. JUnit names matched across all runs (14 normal,
12 sanitizer, zero skipped). These measurements exclude artifact transfer
and independent machine qualification. The local tests exercise the
archive checks with real binaries and simulate the GitHub proof lookup.
Hosted reuse and end-to-end timings still require a protected baseline.

## Core library follow-up

A fresh Linux x86_64 GNU core run passed at **609.08 s** against the
unchanged 840 s budget. All 120 unit, mode and outcome tuples matched
the two-job run. The final run used the same contained SDK and ran core
alone. Other host workloads varied, so these are local qualification
results and do not predict hosted wall time.

Use SDK implementation pairs for testing in both modes and testing-async
in normal mode when no explicit unity setting is present. Keep async
sanitizer translation units separate. As in the JSON fixture, use GCC
`-g1` for the two sanitizer builds on this platform. This retains file
and line diagnostics but omits full local-variable debug information.
The testing and async sanitizer builds took 146.86 s and 163.81 s.
All three executables had decoded source lines and ASan and UBSan
symbols. Each ran with leak detection and halt-on-error enabled.

Conservative GCC garbage collection took 1253.43 s. Pairing async
sanitizer implementations hit the 900 s timeout under the 700 MiB
memory high watermark. Partial batching with full debug information
still took 852.35 s. An interrupted experiment provided no timing.
