# Validation

Run the default workflows through the exact released DockPipe admitted by
`dockpipe.config.json` and `dockpipe.lock.json`, with `DOCKPIPE_BIN` absolute:

```sh
"$DOCKPIPE_BIN" --workflow-file workflows/build/config.yml
"$DOCKPIPE_BIN" --workflow-file workflows/check/config.yml
"$DOCKPIPE_BIN" --workflow-file workflows/test/config.yml
"$DOCKPIPE_BIN" --workflow-file workflows/release/config.yml
```

Build compiles the C++ SDK, command line tools and C++ assertions. Check
rejects Go/Python sources, bytecode and manifests, interpreter/toolchain commands in workflow/CMake scripts,
unpinned CI actions and toolchain-lock drift. All remaining declared workflows
are validated. Tests run compiler oracles, generated runtime fixtures and
ASan/UBSan counterparts. Packaging verifies the installed manifest, writes a
bounded deterministic archive, extracts by exact checksum, and qualifies relocated
tools and an installed CMake consumer. Publication is separate.

Native CI selects the inventory by landing branch for pushes, PRs (including
the base of a native stack) and merge groups. A dev run requires Linux x64
and ARM64, Windows x64 and ARM64 and macOS ARM64. Intel build and TLS jobs
are skipped before runner allocation. Staging, master and full manual runs
require all six, including native macOS x64. Desktop TLS for native qualification
requires three dev results or four full results. The required `test` job
checks scope, each selected producer, package exchange and the matching verified archives.
Forks verify the same archives. Only a dev push in Dockpipe-Industries/pipelang
can retain the release for publication and publish it. The manual package candidate
workflow always verifies six SDKs and requires the desktop providers.

The independent Intel workflow runs at 04:23 UTC on GitHub's default branch
once it reaches master. Failures remain visible without gating dev.
Run `bash workflows/check/assets/scripts/native-ci-contracts.sh` on Linux
for offline routing, aggregate, TLS and archive inventory fixtures.

Full hosted CI runs these workflows on Linux x64 and ARM64, Windows x64 and ARM64,
and macOS 26 on ARM64 and Intel. The platform jobs select the matching DockPipe archive from
the same checksum lock. Source debugging on the physical Windows and M6 hosts
has separate qualification receipts.
All six hosted project shards select active-host narrowing and portable numeric
fixtures in normal and sanitizer modes. Check each native result separately.
Linux ARM64 tests select the installed conservative GCC resource profile to
keep generated sanitizer builds within the native containment memory cap.
Each hosted CI lane builds and checks once, then passes its installed SDK
and workflow executables by SHA-256 to independent test jobs and a
package and relocation job. Each test job qualifies containment on its own
runner. Windows also prepares its pinned compiler tools on each consumer
runner. Each platform check requires its build, tests and package to succeed.
The manual `desktop_replay` mode of Native PipeLang restores a selected
same-repository SDK artifact to diagnose application and TLS failures on one
host. Follow [the installed provider guide](../../../workflows/tls.stream/README.md)
for inputs. This mode skips staging and publication. Keep the selected
host matrix and independent provider results as the qualification gate.

For every dev SDK, the package job verifies the producer SHA-256 on a separate
runner, extracts and relocates the installed SDK and builds and runs the
multi-file `tests/sdk-source-set-consumer` through the exact installed CMake
package. Staging records the same producer digest, compares the SDK tree with
the unpacked release archive and independently verifies all five dev manifest and
archive identities against the generated checksum list. The runner label is a
target selection. Use the Actions job log to distinguish hosted and physical
runs, including the pinned M6 lane. See the [original source debugger evidence](../../concepts/pipelang-direct-native.md).
The declared test workflow runs every group by default. To reproduce a
single group, set `PIPELANG_NATIVE_TEST_SHARD` to `language`, `extended`,
`projects`, `compiler`, or `libraries-runtime` before invoking the test workflow.
Linux CI divides compiler tests into `compiler-models`, `compiler-flow` and
`compiler-async`, and library tests into `libraries-core` and `libraries-json`.
The async job selects the installed `gnu-conservative-gc` resource profile
on both Linux architectures. The original selectors and the default
still run the complete groups. Keep each generator with its consumers. Both
normal and sanitizer builds, audits and calibrated execution deadlines remain
in their owning group. The Linux linked runtime uses those same deadlines.

The isolated Linux JSON workflow (`workflows/test/json.config.yml`) verifies
the SDK directly from its Linux build job and executes every registered
JSON CTest alongside the other platform jobs.
Select `PIPELANG_JSON_TEST_MODE=normal` or `sanitizer` and supply the matching
`PIPELANG_NATIVE_TOOLCHAIN_PROOF`. Linux PRs can reuse verified JSON binaries. Configuration,
generation, SDK checks and the full CTest inventory always run. See the
[native CI measurements and trust rules](../../research/native-ci-qualification.md).

For pull requests and pushes landing on `dev`, the path filter allows
only the prose and CodeQL paths listed in
`ci.yml`. A PR into `dev` may also change just the pinned revision of the
manual analyzer upload. Every other byte of the native workflow must match.
Dev retains the identical-tree exclusion. Unverified comparisons require
fresh validation. GitHub supplies the protection status for
pushes. Pull requests into other branches check the target through the GitHub
API. A failed lookup fails the required check. Pull request edits recompute
scope, including when the base branch changes without a new commit. Full manual
runs always qualify all six hosts, and CodeQL runs independently. New pull
request events cancel earlier native runs for that PR. Branch runs remain
independent.

### Cancelling merged pull requests

On merge, `cancel-merged-pr.yml` uses the PR number to join the native,
CodeQL and stack title concurrency groups. GitHub cancels earlier work in
those groups. The two short cleanup jobs have no repository permissions
and do not check out code. Closing without merging leaves those groups alone.
Keep the group names aligned when renaming a workflow. Manual title checks
have separate groups, as do branch builds and merge candidates.

Skipped checks from unprotected branch pushes use separate names so they
cannot substitute for the required PR checks. Cancelled PRs can release
their summary jobs. Queue candidates still evaluate both required checks
even when a dependency fails or is cancelled.

### Native PR stacks targeting dev

Only the top PR runs the native matrix during review when the merge queue
protects every landing candidate. CodeQL stays independent on every PR.
The pinned shared classifier reads the event. The scope job checks the live
PR head, stack position, size and landing revision before deferring a lower
layer. A changed stack triggers another decision through the `stacked` event.
A missing rule or failed API lookup retains full native CI for a stacked PR.

Deferral requires the effective `dev` rules to require PRs, an `ALLGREEN`
merge queue and the four GitHub Actions checks `test`, `test-windows`,
`CodeQL (Actions)` and `CodeQL (C/C++)`. Keep the rules free of bypass actors.
The two native checks explicitly report intermediate eligibility. They do
not certify a build of that revision. A tip compares against the stack base
so a prose-only final layer cannot hide a TLS change lower in the stack.

### One native run for a complete dev stack

For a single queue candidate, review the individual PRs first. Keep the entire
stack based on current `dev` and wait for the full tip run to finish. Fetch the
stack heads and dev, then preview the landing from a local checkout.

    bash workflows/check/assets/scripts/stack-landing.sh STACK_NUMBER

Use `--create` to open a separate draft against dev at the exact tip commit.
The helper creates one new branch without squashing, rebasing or editing the
review PRs. It rejects queued layers, outstanding reviews, unresolved threads,
missing required results and branches without proven ancestry. Review the
combined diff and satisfy the landing PR's own requirements. Enqueue only
that PR. Check the original PRs for indirect merges after landing. Approvals
are not transferred and the landing branch is a snapshot. If the stack
changes, review the new tip and create a fresh snapshot.

GitHub's **Enqueue stack** can still request one candidate per prefix.
Use it when each prefix must land independently. A lower prefix cannot
inherit a different tree's result. Never enqueue both routes.

For an in-progress PR, the scope job announces its dev base, source commit
and checked-out tree before starting native work. A matching queue or landing
run polls GitHub every 30 seconds for up to two hours, including up to two
minutes to discover the initial scope result. Only a matching announcement
allows the longer wait. A different candidate, failed or cancelled run,
unverified result or timeout falls back to normal native qualification.
The waiting job uses one Linux runner. CodeQL can proceed independently.

The archive job records the dev base, PR head and exact checked-out tree
after native SDK verification. A landing PR or dev merge group can reuse a
successful same-repository Native PipeLang PR run with all three identities
and the five native build jobs plus both required checks. The candidate
must contain the base and match the source tree. Read the scope summary
for the original run. No artifacts or executable files are restored for reuse.
A changed base, different tree, incomplete API response or missing receipt
requires ordinary qualification. Rerun the original tip to refresh evidence
after external runner changes that Git cannot detect.

CodeQL runs independently. Staging and master keep all six hosts.
Dev publication still builds fresh release artifacts on protected push.
Neither a deferred nor a reused run can issue a qualification receipt.

Before removing the queue, first disable deferral, refresh all outstanding
deferred checks with full runs and verify the results on current heads.
Removing a rule alone cannot invalidate green checks already reported.
Run `bash workflows/check/assets/scripts/native-ci-contracts.sh` to exercise
routing, candidate checkout and required checks without credentials.

GitHub Actions keeps disposable native SDK archives, toolchains, installed SDKs,
and build, test, check, JSON, and package proofs under the runner's job temp
directory. Workflows pass it to fallback temporary-file operations through
`TMPDIR` on POSIX and `TEMP`, `TMP`, and `TMPDIR` on Windows. On shared
workers, each Actions registration needs its own runner work directory.
The Actions runner clears its own temp directory between jobs, including after
an interrupted job when the next job starts. Cleanup depends on the runner
account being able to remove its files.

SDK consumers verify and extract the local bundle before deleting the downloaded
copy. Uploaded SDK and timing artifacts keep their existing retention.
Dev proof artifacts expire after seven days. Compare
filesystem free space before download and after archive removal with the
archive and restored-proof storage logged at extraction. On a shared disk,
account for other active jobs when comparing filesystem snapshots.

The build workflow includes the direct object compiler and the supported host's
application runtime in the SDK by default. The release workflow packages the
selected build and records both files in its manifest. Set
`PIPELANG_BUILD_NATIVE_OBJECT_PROOF=OFF` for a compatibility-only workflow build.
Direct CMake configuration defaults to `ON` in a fresh build directory and
honors the cached selection in an existing build directory.

On Linux, the first build bootstraps only the C++ containment runner/probe
inside one verified systemd unit. It checks memory.max=1GiB, memory.high=700MiB, no swap and
128 tasks, with an 800MiB proactive stop. The probe then exercises nine failure
contracts before the runner controls full builds. A qualified absolute runner
and its SHA256, or a checksum-pinned native SDK seed archive, may be supplied
instead. These are optional inputs, not dependencies on a historical SDK.

Every Linux full job retains the existing aggregate cap of 2GiB, memory.high=1536MiB,
zero swap and 384 tasks; workload units retain the above 1GiB/800MiB limits.
Linux execve tracing uses strace's syscall filter when the installed tracer
supports it, avoiding stops for unselected syscalls. Descendant execve coverage
and execution audits remain unchanged; unavailable kernel filtering retains
ordinary tracing. Sanitizer runtime exceptions to tracing remain as below.

The proof estate cap remains 8GiB. Accounting does not follow symbolic/reparse
entries. Windows counts their own allocation and refuses redirected estate roots;
SDK/package/source admission separately rejects reparse inputs. The cap covers the
selected proof directory, not every filesystem write by a workload. Windows
receipts explicitly report that filesystem write isolation is not provided.
Heavy compilation is sequential. Failed and
partial proof stays available. Do not restart the old large research campaign.

Use fresh absolute paths outside the checkout for
`PIPELANG_NATIVE_TOOLCHAIN_PROOF`, `PIPELANG_NATIVE_COMPAT_PROOF`,
`PIPELANG_NATIVE_CHECK_PROOF` and `PIPELANG_NATIVE_PACKAGE_PROOF` when explicit
proof ownership is needed. Otherwise the wrappers allocate temporary roots.
`PIPELANG_NATIVE_BUILD_DIRECTORY` selects an explicit build cache. Default
Unix build success updates ignored `bin/native-current`; packaging updates
`bin/native-package`. Windows build success records its SDK/proof paths in ignored
`bin/native-current.json`. Set `PIPELANG_NATIVE_TOOL_PATH` to a native-only tool path
for a restricted-environment proof on Unix. Linux execution traces are audited
in C++. Its sanitizer runtime units are untraced because LeakSanitizer refuses
ptrace; their normal counterparts and compilation are traced. Native macOS and
Windows use explicit compiler/tool paths and native-only producer PATHs; this
does not claim Linux syscall tracing on those platforms.

The POSIX C++ fixture sanitizer builds use `-g1` to keep file and line reports
within the existing memory limits. The direct native runtime sanitizer build
uses the same level for its C++ SDK objects. The PipeLang source debugger
checks use the native compiler's debug profile.

Focused suite/runtime selectors provide subset evidence only. Default tests
include all declared modern suites, C++ source/runtime fixtures, inheritance and
view/style oracles. An exact prior containment receipt may be reused via
`PIPELANG_NATIVE_CONTAINMENT_ADMISSION` and its SHA256; otherwise the probe reruns.
Frozen v0.0.0.1 inputs/digests remain unchanged. Retired historical profiles/APIs
are not support promises and do not need executable replicas.

Local Linux/headless/installed-SDK proof does not establish Windows/macOS,
native interactive UI, hosted CI, signed release or publication acceptance.
The [migration task](../tasks/native-toolchain-20261030.md) owns current evidence.

Windows/macOS qualification is in progress in the
[cross-platform task](../tasks/native-cross-platform-20261031.md). The owner
explicitly authorized distinct native platform policies while retaining Linux's
limits. macOS sampled receipts identify their lack of kernel hard memory/thread,
zero-swap and escape-prevention guarantees; they never inherit Linux acceptance.
The physical M6 is native macOS evidence. Windows uses the existing guest VM.

The root workflow commands dispatch through CMake to the existing Unix scripts
or workflow-owned Windows PowerShell scripts. Windows selects the pinned native
LLVM-MinGW x64 UCRT toolchain, CMake and Ninja archives in the build workflow's
windows-toolchain.json; it does not require a system compiler installation.
Optional debugger/Python content in the upstream tool archive is not on the
producer PATH or redistributed in the installed SDK. Static runtime notices
and their upstream provenance are included in Windows SDK manifests/packages.

Windows source bootstrap admits suspended processes to a Job Object before
resuming them. Workload commit caps are 1 GiB with an 800 MiB proactive stop;
aggregate jobs use 2 GiB with an 1800 MiB stop. Active-process caps are 128/384,
with separately sampled thread stops at the same counts. Commit limits do not
prevent swap. Independent native probes must pass before these source changes
establish Windows acceptance. Windows ASan/UBSan and macOS sanitizer runs disable
LeakSanitizer; they do not claim Linux leak-detection coverage.

Source-only qualification transfers verify every file's bytes before normalizing
the temporary checkout's modification times to receiver UTC. ZIP DOS timestamps
can otherwise put CMake inputs in the future across time zones and keep Ninja's
build manifest dirty. This changes task-owned checkout metadata only. An optional
PIPELANG_NATIVE_STOPWATCH_DEADLINE bounds Windows bootstrap/job/unit execution
using an inherited monotonic deadline; the controller owns its derivation from
the user's requested stop time.

For a focused fixture check, `PIPELANG_NATIVE_FIXTURE_SELECTION` accepts a
space-separated list of exact declared C++ fixture names (for example,
`list_read_objects initialization_budget_runtime`). Its default is `all`;
empty, unknown or unavailable selections fail. Suite generation and compiler
oracles still run, and every selected fixture runs both normal and ASan/UBSan
builds and executions. Combine with the existing suite/runtime selectors when
appropriate. Such a run is selected evidence; the unchanged default workflow
remains the terminal full-regression gate. The `project` fixture uses the installed
SDK project generator and the same source/native consumer authoring as the SDK
index/incremental tests, then runs both normal and ASan/UBSan binaries through this
existing contained fixture lane. POSIX retains `fixture-selection.txt`,
and the Windows acceptance receipt records the selection.

## Test deadline coverage

The installed Linux JSON CTest project and the Linux native shard's direct JSON
runs read the same architecture and mode deadlines from `tests/json/CMakeLists.txt`.
The installed workflow also records generation separately from C++ compilation,
enforces peak and retained proof disk budgets, and enables the calibrated
runtime and resident-memory checks on normal Linux x64.

The remaining owners for per-test calibration are the five native test shards
on each host, the Windows and macOS direct JSON runs, the SDK build and
package/relocation test executables, the containment probe, and the standalone
CTest projects. The latter include the testing and testing-async libraries,
file streams, crypto streams, Workspace IO, the native C# SDK, the compile
resource profile, native DI and its lifecycle project, model views, native
assignment order, Qt contexts and bindings, and the settings example.
The debug and optional language/runtime workflows also invoke contract
executables directly. Those entry points still use their existing outer
containment or CTest policies.

Native shard jobs upload a unit timing CSV for each platform, shard and run
attempt. Use completed samples from the same platform, mode and unit when
calibrating deadlines. The elapsed values include contained-unit startup and
teardown. Build, generation and audit receipts remain identifiable by their
unit names so they can be excluded from runtime deadline calibration.

The Linux x64 Testing library contracts use the same deadlines in CTest and
the direct runtime shard. Five contained repetitions per mode on GCC 11.4
measured these maximum wall times, including the unit shell and containment
overhead.

| Executable | Normal observation / deadline | ASan/UBSan observation / deadline |
| --- | ---: | ---: |
| `testing_contracts` | 0.056 s / 2 s | 0.081 s / 3 s |
| `testing_probe_contracts` | 0.078 s / 2 s | 0.316 s / 3 s |
| `testing_async_contracts` | 0.117 s / 4 s | 0.251 s / 5 s |

The async ceilings also allow the fixture's bounded 3-second observer to
return its own failure before the test is terminated.

The Linux x64 native build and compiler shard also time their self-contained
oracle executables separately. Five contained GCC 11.4 repetitions found a
maximum of 0.163 s for compiler intelligence and 0.097 s among the ten
composition, DI and object-root tests, source formatting and async-finally
storage. The compiler intelligence budget is 3 s. The other twelve budgets
are 2 s. These ceilings leave room for scheduler and execution tracing overhead.

The pinned macOS ARM64 reusable workflow runs the checked-out test scripts.
The macOS test launcher therefore emits the same timing CSV in its CI log,
bounded by `Native test timings BEGIN` and `Native test timings END` lines.

The two Linux x64 compile-resource-profile consumers each passed in under
0.01 s in the default, partitioned and conservative-GCC configurations.
CTest gives each consumer 2 s, independently of the configure and build deadlines.

The Linux x64 language shard gives the ten header-only runtime fixtures 2 s
in normal mode and 3 s under ASan/UBSan. The separate fast-math UInt32 fixture
uses 2 s. Paired local GCC 11.4 and hosted GCC 13.3 runs observed maxima of
0.108 s normal and 0.409 s under sanitizers. These ceilings apply to runtime
execution and allow for startup and trace overhead. [Hosted language shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332/job/143902988529).

The Linux x64 extended shard applies the same 2 s normal and 3 s ASan/UBSan
ceilings to its 22 header-only fixtures. Local and hosted repetitions observed
a maximum of 0.118 s normal and 0.608 s under sanitizers, both in the object
list-read fixture. [Hosted extended shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332/job/143902988476).

Eight Linux x64 compiler-shard runtime fixtures have matched local GCC 11.4
and hosted GCC 13.3 timing samples. The seven generic member, static method,
variable inference, bounded call and member-binding executions use 2 s normal
and 3 s with ASan/UBSan. Their measured maxima were 0.067 s and 0.108 s.
The class-inheritance fixture ran in at most 0.256 s normal and 1.300 s under
sanitizers, so it uses 2 s and 5 s. [Hosted compiler shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332/job/143902988450).

The async-finally and loop-flow source fixtures also use 2 s normal and 3 s
with ASan/UBSan. The local and hosted runtime maxima for those four executions
were below 0.091 s. The local default GCC build of the async-finally sanitizer
fixture hit its compiler watchdog under memory pressure. The same local
translation unit compiled in 40.68 s with the installed conservative GCC
memory profile, and its runtime contract passed.

The Linux x64 projects shard applies 2 s normal and 3 s ASan/UBSan deadlines
to 29 runtime executions. Paired local GCC 11.4 and hosted GCC 13.3 runs
observed maxima of 0.102 s normal and 0.164 s with sanitizers. The project
generation, compiler and link commands keep their own watchdogs. [Hosted projects shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332/job/143902988669).

The Linux ARM64 projects shard uses the same ceilings for its 27 direct test
runs. Two hosted runs observed maxima of 0.079 s normal and 0.350 s with
sanitizers. [First Linux ARM64 projects shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332),
[repeat Linux ARM64 projects shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47010966719).

Two successful hosted runs of these shards support language and extended deadlines for
Linux ARM64, macOS Intel and Windows x64. The general fixture ceilings are
2 s normal and 3 s with ASan/UBSan. Linux ARM64 sanitizer exceptions are
20 s for fundamentals, 120 s for UInt32 and 10 s for object list reads.
Their observed maxima were 11.430 s, 71.201 s and 5.572 s, respectively.
macOS Intel gives UInt32 and object list reads 5 s under sanitizers after
observed maxima of 1.273 s and 1.017 s. The Windows sanitizer maxima were
0.536 s for the language group and 0.702 s for extended.
[First hosted matrix](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332),
[repeat hosted matrix](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47010966719).

The Linux ARM64 and macOS Intel compiler shards use 2 s normal and 3 s
sanitizer ceilings for the direct fixture executions with two completed
timing receipts. Class inheritance under sanitizers gets 25 s on Linux
ARM64 and 5 s on macOS Intel after maxima of 14.149 s and 1.793 s. The two
Linux ARM64 execution-segment DI variants get 6 s under sanitizers after a
maximum of 2.140 s. Compiler-intelligence and source-formatting tests use
3 s and 2 s, respectively. The repeat matrix was superseded before the later
compiler fixtures finished. Their ceilings need a second timing sample.
[First hosted matrix](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332),
[repeat hosted matrix](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47010966719).

The Windows x64 runtime shard uses the two hosted library samples to time its
direct JSON and Testing runs. JSON executions have a 3 s ceiling, including
the separately launched aggregate sanitizer cases. The maximal input sanitizer
case uses 6 s after an observed maximum of 1.842 s. Testing and scoped probes
use 2 s normal and 5 s with ASan/UBSan, with an observed sanitizer maximum of
1.015 s. Async Testing uses 4 s normal and 6 s with sanitizers, preserving room
for its bounded observer. [First Windows runtime shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332/job/143907200634),
[repeat Windows runtime shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47010966719/job/143940810285).

Two macOS Intel and Linux ARM64 runtime-shard samples also support deadlines
for the three Testing library executables. macOS Intel's observed maxima were
0.314 s normal and 0.603 s with sanitizers. It uses the same deadlines as Linux
x64. Linux ARM64's sanitizer scoped-probe and async maxima were 1.570 s and
1.789 s. Their ceilings are 5 s and 6 s, with the other limits matching Linux
x64. macOS Intel's six direct JSON tests use 3 s, with 8 s for the sanitizer
maximum-input test, whose observed maximum was 2.945 s.
[First macOS Intel runtime shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332/job/143906955909),
[repeat macOS Intel runtime shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47010966719/job/143940670788),
[first Linux ARM64 runtime shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332/job/143902822991),
[repeat Linux ARM64 runtime shard](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47010966719/job/143937047114).

The Windows x64 compiler and projects shards use paired hosted timings for 86
direct test runs. The observed maxima were 0.216 s normal and 0.316 s with
sanitizers, excluding the class-inheritance sanitizer test at 1.067 s. The
ceilings are 2 s normal and 3 s with sanitizers, with 5 s for that exception.
Generation, C++ compilation and nested build proofs keep their own watchdogs.
[First hosted matrix](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332),
[repeat hosted matrix](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47010966719).

Two macOS ARM64 runs measured maxima of 0.271 s for language fixtures, 0.148 s
for extended fixtures, 0.102 s for projects and 0.149 s for generic runtime
fixtures. These tests use 2 s normal and 3 s with ASan/UBSan. The six direct
JSON contracts use 3 s in either mode after a maximum of 0.696 s. Testing uses
the same deadlines as macOS Intel after a maximum of 0.163 s. The 26 generic
runtime runs also use 2 s normal and 3 s with sanitizers on Linux x64, macOS
Intel and Windows x64. Their slowest measured run was 0.698 s.
[First macOS ARM64 matrix](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47010966719),
[repeat macOS ARM64 matrix](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47019578690).

The same generic runtime fixtures use 2 s normal and 3 s with ASan/UBSan in
the Linux x64 linked-runtime profile. The installed-SDK linked run and three
contained replays produced 104 successful runs, with maxima of 0.190 s normal
and 0.601 s with sanitizers. Normal executions retain their execution audit.

The same macOS ARM64 matrices covered 75 direct compiler-shard runs. The
fixture ceilings are 2 s normal and 3 s with sanitizers. Class inheritance was
the slowest fixture at 0.248 s normal and 0.398 s with sanitizers. The compiler
intelligence, formatting, and async-finally storage executables use 3 s, 2 s,
and 2 s, respectively.

The complete paired Linux x64 compiler reports also covered 75 direct runs.
They use the same ceilings as macOS ARM64, with 5 s for class inheritance
under sanitizers after a maximum of 1.300 s. The other sanitizer runs were
at or below 0.127 s. [First Linux x64 matrix](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47001253332),
[repeat Linux x64 matrix](https://github.com/Dockpipe-Industries/pipelang/actions/runs/47010966719).

### Test deadline inventory

| Entry point | Test deadline owner | Remaining calibration |
| --- | --- | --- |
| `workflows/test` and the hosted native matrix | POSIX and Windows fixture launchers for language, extended, projects, compiler, and libraries-runtime | Remaining platform-specific fixtures, linked-mode fixtures, and tests embedded in compiler oracles |
| Linux JSON normal and ASan/UBSan jobs | `tests/json` CTest properties for the separate parser, writer, and typed workloads | Repeat measurements for execution resource budgets outside Linux x64 normal |
| Standalone CTest projects | Each project's test properties, including `tests/testing`, `tests/compile-resource-profile`, native DI and lifecycle, native model views, Qt context and metadata, crypto and file streams, workspace I/O, the C# ABI bridge, and settings examples | Per-mode receipts for the projects and platforms still using a default or an outer watchdog |
| `workflows/build`, `workflows/check`, and `workflows/release` | Native containment probes, build and package proof steps, and installed-SDK smoke tests | Per-test ceilings for nested proof commands that currently share a stage deadline |
| `workflows/native.debug`, `workflows/context.check`, `workflows/di.check`, and `workflows/foundation.check` | The qualification workflow and any CTest project it runs | Runtime ceilings for individual checks currently sharing a watchdog with generation, compilation, linking, or debugger setup |
| `workflows/crypto.build`, `workflows/sqlite.build`, and `workflows/tls.build` | Optional dependency qualification and its installed-consumer tests | Separate calibrated deadlines for consumer and upstream test execution where the workflow includes them |

Use successful timing receipts from the owning platform and mode when adding a
ceiling. Keep build watchdogs and whole-job deadlines in their owning workflows.

Standalone Linux x64 CTest gives Qt binding metadata and assignment order 2 s
in the normal profile. Assignment order uses 3 s with ASan/UBSan. Five runs
per workload and mode on GCC 11.4 produced maxima of 0.055 s for Qt metadata
and 0.065 s normal and 0.066 s with sanitizers for assignment order. The
assignment fixture used the verified installed SDK in both modes.

The six standalone Linux x64 DI and lifecycle tests use 2 s in the header-only
and compiled profiles and 4 s with ASan/UBSan. Five repetitions of each test
and profile with the verified installed SDK on GCC 11.4 measured maxima of
0.240 s normal and 0.962 s with sanitizers. The DI workflow's CTest log records
the maximum beside the test output, including when a test times out.

The Linux x64 SDK build runs the generated companion and scalar executables
with 2 s deadlines. The installed build and five contained replays of each
executable took at most 0.068 s, including execution tracing. Hosted builds
report these and the other contained phases as the `toolchain-build` timing
group, with one elapsed value per phase or test unit.

## Native portability gate

The required `test` job collects all six native results on full pull requests
and merge groups. Full pull requests also require exact SDK staging and desktop
OpenSSL and Rustls jobs. The Linux library shards exercise both providers.
The existing scoped exclusions are recorded by the change-scope job. Manual
desktop replay is diagnostic evidence only.

The model harness records `executed-fixtures.txt` in each fresh proof. Full
hosted runs must match the expected IDs in
`workflows/test/assets/scripts/portable-fixtures.txt` for the selected shard.
Linux splits the compiler and library groups. Desktop jobs combine them.
This check covers selectable model fixtures. Provider, application, native ABI
and individual assertions inside those fixtures need their own evidence.

The manual **Native SDK package candidate** workflow runs six native producers,
the Linux disconnected installation test and the desktop provider matrix. The
candidate contains six normalized SDK archives, `sdk-release.json` and
`SHA256SUMS.txt`. The shared staging action checks six distinct producer IDs,
each input digest, the compiler format and the extracted SDK contents before
upload. It does not publish a release or promote a version.
