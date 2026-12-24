# Native portability register

This register tracks [the 53 stories from the dev audit at 76c2e49](https://github.com/Dockpipe-Industries/pipelang/issues/362).
Each SDK staging run pairs the register at its revision with the selected archive digests
in the workflow summary. Read an entry as the status of the named case only.
A library can work while a particular operation or test is missing.
The PR check compares every target with its base revision. A Path must stay a
Path. An Opt can become a Path. Pending qualification and confirmed gaps can
be reclassified as evidence changes. Keep all rows and target columns.

* **Path** means the code or campaign is present. Native results remain to be checked.
* **Gap** means the operation is unavailable under the stated contract.
* **Opt** means a provider, separate workflow or explicit selection is required.
* **Due** means equivalent qualification remains outstanding.

The libraries shards build the same twelve installed JSON contracts in normal
and sanitizer modes and run the normal large-array boundary. CI compares the
CMake registrations with [the inventory](../tests/json/portable-contracts.txt)
and requires a completed receipt per execution. Windows splits two sanitizer
workloads into operations and aggregate phases. The calibrated Linux x64
resource regression and Linux ARM64 paired comparison retain their own budgets.
Desktop jobs require five installed samples each of four native and three
generated codec workloads. Each sample has a 45-second deadline and the
full profile has a 600-second cap. The host library shard limits still apply.
Windows measures the process working set and macOS reports resident memory
in KiB. The CI timings step prints each sample and rejects missing, duplicate
or incomplete profiles. Desktop paired baselines and per-metric calibration
remain pending.

The installed authoring test verifies a detached signature and rejects edits
between review and signing. Local registry tests cover initialization, owner binding, staging, mirrored
publication and withdrawal. A reader pins the primary release, observes its
withdrawal and rejects a stale signed mirror without changing its lock or
trust floor. The installed CLI also exercises a failure replacing each
public pointer in turn. Both origins must retain a verifiable signed index
for the advanced private head. Retrying under a new writer lease must
restore agreement before withdrawal. The upload preflight rejects a mismatched destination
before transfer. Desktop conditional writes and cancellation need qualification.
[DockPipe #508](https://github.com/Dockpipe-Industries/dockpipe/pull/508)
published [six native CLI archives](https://github.com/Dockpipe-Industries/dockpipe/releases/tag/cli-candidate-0.6.50-staging.8327f97bca2aa1978c5fd51f3a383535ff07eae7).
The lock requires all six binaries and checks the coordinator architecture
independently of the SDK. Windows ARM64 cannot select the x64 coordinator.
The [Windows ARM64 build](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51649665254/job/159652581723)
verified the published coordinator as ARM64 before building and checking.

### Shared native applications

Linux uses the existing `--linux-shared-runtime` contract. The Windows and
macOS SDKs provide a separate CMake link path for generated application
objects. Verify the native SDK first, then include
`share/pipelang-model/native-application/StageDesktopRuntime.cmake`.
Call `pipelang_stage_desktop_runtime("${bundle}" "${sdk_digest}")` with an
existing physical directory. Link each generated object with
`${PIPELANG_DESKTOP_RUNTIME_LINK}` using the SDK's native C++ toolchain.
Move the executables together with `${PIPELANG_DESKTOP_RUNTIME_NAME}`.
The entry archive belongs to each program. The versioned library is common
to all programs built from the same SDK. Staging checks the library CPU against
the configured SDK target before writing and refuses an existing library
whose bytes differ. Static applications retain their independent entry point.

The installed library campaign exercises two applications after relocation,
checks a missing library, rejects a substituted payload, and runs a static
control with the library removed. Native desktop qualification is pending.
The Linux-specific CLI flag does not select the desktop CMake path.

The standalone Linux TCP campaign also injects descriptor failures with GNU
linker wrappers. The six installed suites exercise loopback and sibling
cancellation, synchronous byte lifetime and stack limits. Desktop descriptor
fault injection still needs qualification.

The installed Encoding probe exercises standard and binary Base64 vectors, invalid
input and the exact decoded byte ceiling. Archive format checks remain separate.

No row claims a native pass. For execution evidence, follow the individual job
at the recorded run, check the executed cases and match the archive digest.
The story holds the acceptance tests. Recheck those tests when changing a row.
The columns cover Linux, macOS and Windows in x64 and ARM64 order.

| Story | Operation or test | Linux x64 | Linux ARM64 | macOS x64 | macOS ARM64 | Windows x64 | Windows ARM64 |
|---|---|---|---|---|---|---|---|
| [#354](https://github.com/Dockpipe-Industries/pipelang/issues/354) | Active rounding and float32 narrowing | Path | Path | Path | Path | Path | Path |
| [#376](https://github.com/Dockpipe-Industries/pipelang/issues/376) | Floating controls in source and SDK with hosted failure and cancellation | Path | Path | Path | Path | Path | Path |
| [#355](https://github.com/Dockpipe-Industries/pipelang/issues/355) | Hosted release lowering and evaluation budgets | Path | Path | Path | Path | Path | Path |
| [#344](https://github.com/Dockpipe-Industries/pipelang/issues/344) | Checked C operations, modules and borrowed identifiers | Path | Path | Path | Path | Path | Path |
| [#364](https://github.com/Dockpipe-Industries/pipelang/issues/364) | Direct-native object and executable suite | Path | Path | Path | Path | Path | Path |
| [#187](https://github.com/Dockpipe-Industries/pipelang/issues/187) | Prebuilt native dependency manifest admission | Path | Path | Path | Path | Path | Path |
| [#96](https://github.com/Dockpipe-Industries/pipelang/issues/96) | Hosted source debugger | Opt | Due | Due | Due | Due | Due |
| [#97](https://github.com/Dockpipe-Industries/pipelang/issues/97) | Installed profiling and race detection | Opt | Due | Due | Due | Due | Due |
| [#356](https://github.com/Dockpipe-Industries/pipelang/issues/356) | Shared native application runtime | Path | Path | Path | Path | Path | Path |
| [#357](https://github.com/Dockpipe-Industries/pipelang/issues/357) | Linked model suite | Opt | Opt | Opt | Opt | Opt | Opt |
| [#365](https://github.com/Dockpipe-Industries/pipelang/issues/365) | Separate foundation, composition and context campaigns | Opt | Due | Due | Due | Due | Due |
| [#51](https://github.com/Dockpipe-Industries/pipelang/issues/51) | Installed testing library fixtures | Path | Path | Path | Path | Path | Path |
| [#156](https://github.com/Dockpipe-Industries/pipelang/issues/156) | Disposable workspace ownership | Path | Path | Path | Path | Path | Path |
| [#297](https://github.com/Dockpipe-Industries/pipelang/issues/297) | Managed child trees and duplex shutdown | Path | Path | Path | Path | Path | Path |
| [#338](https://github.com/Dockpipe-Industries/pipelang/issues/338) | Staged native process entry | Path | Path | Path | Path | Path | Path |
| [#375](https://github.com/Dockpipe-Industries/pipelang/issues/375) | Timer and pipe readiness cancellation triggers | Path | Path | Path | Path | Path | Path |
| [#368](https://github.com/Dockpipe-Industries/pipelang/issues/368) | Resolver deadline and slot recovery | Path | Path | Path | Path | Path | Path |
| [#157](https://github.com/Dockpipe-Industries/pipelang/issues/157) | TCP peers, synchronous byte lifetime and stack budgets | Path | Path | Path | Path | Path | Path |
| [#85](https://github.com/Dockpipe-Industries/pipelang/issues/85) | Regular file byte source | Path | Path | Path | Path | Path | Path |
| [#341](https://github.com/Dockpipe-Industries/pipelang/issues/341) | Installed file streams with crypto | Opt | Opt | Opt | Opt | Opt | Opt |
| [#342](https://github.com/Dockpipe-Industries/pipelang/issues/342) | Workspace mutation operations | Path | Path | Path | Path | Path | Path |
| [#299](https://github.com/Dockpipe-Industries/pipelang/issues/299) | Root identity and containment case equivalence | Path | Path | Path | Path | Path | Path |
| [#371](https://github.com/Dockpipe-Industries/pipelang/issues/371) | Held-root atomic replacement | Path | Path | Path | Path | Path | Path |
| [#372](https://github.com/Dockpipe-Industries/pipelang/issues/372) | Held-root append | Path | Path | Path | Path | Path | Path |
| [#373](https://github.com/Dockpipe-Industries/pipelang/issues/373) | Exclusive output with SDK crypto | Path | Path | Path | Path | Path | Path |
| [#361](https://github.com/Dockpipe-Industries/pipelang/issues/361) | Pinned ZIP, TAR.GZ and Encoding vectors | Path | Path | Path | Path | Path | Path |
| [#336](https://github.com/Dockpipe-Industries/pipelang/issues/336) | Installed TLS provider handoff | Path | Path | Path | Path | Path | Path |
| [#339](https://github.com/Dockpipe-Industries/pipelang/issues/339) | Full PR TLS jobs with both providers | Path | Path | Path | Path | Path | Path |
| [#340](https://github.com/Dockpipe-Industries/pipelang/issues/340) | CryptoStream comparison campaign | Opt | Opt | Opt | Opt | Opt | Opt |
| [#367](https://github.com/Dockpipe-Industries/pipelang/issues/367) | Standalone CryptoStream and Rustls source builds | Opt | Opt | Opt | Opt | Opt | Opt |
| [#343](https://github.com/Dockpipe-Industries/pipelang/issues/343) | Installed SQLite consumer | Path | Path | Path | Opt | Path | Path |
| [#350](https://github.com/Dockpipe-Industries/pipelang/issues/350) | SQLite with pinned archive on separate ARM Mac job | Path | Path | Path | Opt | Path | Path |
| [#134](https://github.com/Dockpipe-Industries/pipelang/issues/134) | Installed JSON contracts and regression budgets | Path | Path | Path | Path | Path | Path |
| [#172](https://github.com/Dockpipe-Industries/pipelang/issues/172) | Live OpenAPI integration | Path | Path | Due | Due | Due | Due |
| [#332](https://github.com/Dockpipe-Industries/pipelang/issues/332) | Package init, add, install, update and bind-host | Path | Path | Path | Path | Path | Path |
| [#358](https://github.com/Dockpipe-Industries/pipelang/issues/358) | Package pack and describe | Path | Path | Path | Path | Path | Path |
| [#359](https://github.com/Dockpipe-Industries/pipelang/issues/359) | Signed registry administration and publishing | Path | Path | Due | Due | Due | Due |
| [#360](https://github.com/Dockpipe-Industries/pipelang/issues/360) | Independent disconnected installation | Path | Path | Due | Due | Due | Due |
| [#370](https://github.com/Dockpipe-Industries/pipelang/issues/370) | Relocated local package overrides | Path | Path | Path | Path | Path | Path |
| [#52](https://github.com/Dockpipe-Industries/pipelang/issues/52) | Installed editor suite | Path | Path | Path | Path | Path | Path |
| [#166](https://github.com/Dockpipe-Industries/pipelang/issues/166) | Installed SARIF corpus and clean controls | Path | Path | Path | Path | Path | Path |
| [#54](https://github.com/Dockpipe-Industries/pipelang/issues/54) | Settings screen interaction parity | Due | Due | Due | Due | Due | Due |
| [#86](https://github.com/Dockpipe-Industries/pipelang/issues/86) | Native docs renderer | Path | Path | Path | Path | Path | Path |
| [#366](https://github.com/Dockpipe-Industries/pipelang/issues/366) | Relocated examples and versioned support claims | Path | Path | Path | Path | Path | Path |
| [#363](https://github.com/Dockpipe-Industries/pipelang/issues/363) | Leak and address checking equivalence | Path | Path | Due | Due | Due | Due |
| [#369](https://github.com/Dockpipe-Industries/pipelang/issues/369) | Containment probes and tool audit fixtures | Path | Path | Path | Path | Path | Path |
| [#82](https://github.com/Dockpipe-Industries/pipelang/issues/82) | Build disk budget | Opt | Due | Due | Due | Due | Due |
| [#201](https://github.com/Dockpipe-Industries/pipelang/issues/201) | Compiler performance dispatch | Opt | Opt | Opt | Opt | Opt | Opt |
| [#202](https://github.com/Dockpipe-Industries/pipelang/issues/202) | Fixture regression budgets | Path | Path | Path | Path | Path | Path |
| [#374](https://github.com/Dockpipe-Industries/pipelang/issues/374) | Native build coordinator without emulation | Path | Path | Path | Path | Path | Path |
| [#84](https://github.com/Dockpipe-Industries/pipelang/issues/84) | Extraction retry after publication failure | Path | Path | Path | Path | Path | Path |
| [#61](https://github.com/Dockpipe-Industries/pipelang/issues/61) | Manual SDK candidate | Opt | Opt | Opt | Opt | Opt | Opt |
| [#362](https://github.com/Dockpipe-Industries/pipelang/issues/362) | Selectable fixture inventory on native CI | Path | Path | Path | Path | Path | Path |

## Launcher cancellation probes

For an entry with an explicit body token and no argument array, select one
trigger. Use `--cancel-body-after-ms=100` for a timer (1 to 60000 milliseconds)
or pipe a byte to `--cancel-body-on-stdin`. Pipe readiness leaves the input
unread. On POSIX, `--cancel-body-on-readable-fd=3` also accepts a separate
open descriptor numbered 3 or higher. Argument-taking programs receive these
strings as application arguments. The installed crypto tests verify that a
cancelled stream releases its ticket and that the provider regains capacity.

## Foundation, context and dependency injection

The headless campaign for [#365](https://github.com/Dockpipe-Industries/pipelang/issues/365)
uses the installed SDK on all six hosts. The table maps the focused workflows
to required job receipts.

| Scope | Required job | Cases |
|---|---|---|
| Foundation | Language | `iteration`, `failure-cleanup` |
| Foundation | Extended | `result_interface`, `result_propagation`, `result_propagation_worker`, `typed_host_errors`, `byte_buffer_iteration`, `byte_buffers`, `byte_buffer_objects` |
| Context | Build | `context-source-profile-tests`, `composition-factory-profile-tests`, `di-OrdinaryExecutionAllocation-tests` |
| Context | Extended | `context_owner_source`, `context_ownership`, `context_publication` |
| Dependency injection | Injection | `di` covers integration, concurrency and shadowing. `lifecycle` covers integration, async disposal and hostile callbacks. |

Injection requires each consumer in header-only, compiled and instrumented
compiled modes. Its 18 executions share the original 1800-second campaign
budget. Linux ARM64 uses GNU C++ for header-only and compiled consumers
and Clang 18 with ASan, UBSan and leak detection for sanitizer builds.
The four-second deadline and 2,200 scope iterations are unchanged.
Windows ARM64 uses UBSan alone. Qt receiver teardown, WASM and
focused installed project variants need independent results.

The [Linux ARM64 injection job](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51649665254/job/159662935375)
at `dd2e1da8` recorded 0.183 seconds for the instrumented integration
test and 0.251 seconds for lifecycle integration. All six sanitizer
executions passed. Total measured process time was 413.397 seconds.

A Linux x64 test with Qt 6.10.3 and SDK manifest
`702e31fc65a8f08f4c09fb18f45e5390a891578285eee924842fe881c0ac2895`
ran the installed headers and model compiler with a separately built
`pipelang-qt-bindc`. The context receiver and destruction assertions passed
in normal and ASan/UBSan builds with leak detection enabled. No other
platform or WASM result is implied.

## Fixture timing limits

The initial reference values below are measured seconds, rounded down, from
[run 51396712701](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51396712701)
and [run 51438992029](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51438992029).
Each cell shows reference / ceiling. For macOS ARM64 the higher of hosted and
physical timings sets the reference. Failed or partial runs are excluded.

| Native host | Language | Extended | Projects | Compiler | Libraries |
|---|---|---|---|---|---|
| Linux x64 | 177 / 360 | 240 / 480 | 899 / 1800 | split | split |
| Linux ARM64 | 261 / 540 | 550 / 1140 | 1195 / 2400 | split | split |
| macOS x64 | 273 / 600 | 654 / 1320 | 1061 / 2160 | 2075 / 4200 | 1846 / 3720 |
| macOS ARM64 | 145 / 300 | 184 / 420 | 585 / 1200 | 1013 / 2040 | 680 / 1380 |
| Windows x64 | 143 / 300 | 242 / 540 | 261 / 1200 | 1221 / 2460 | 532 / 1080 |
| Windows ARM64 | 172 / 360 | 260 / 540 | 257 / 1200 | 1169 / 2340 | 715 / 1440 |

These provisional ceilings allow about twice the reference for runner variation.
Windows projects used to include only seven sanitizer runs. The new requirement
is seventeen on every host. The provisional Windows project ceiling uses the
hosted ARM Mac allowance until Windows has a full measurement. Revisit it with
the first successful full Windows reports. Existing per-unit deadlines and
split Linux budgets in native-budget.awk still apply.

The timing gate sums completed unit receipts in milliseconds. It excludes queue
time and requires both SDK checks. A reused Linux report retains its original
dev run, artifact and input digest. Only fresh executions establish new timings.

## Containment evidence

The native probes check deadline errors, memory pressure, descendant cleanup
and storage refusal using each platform's own mechanisms. Linux can throttle
at memory.high until the unit times out. In that case the probe also requires
a rise in the unit's throttle counter. Windows checks the complete ordered
Job Object probe list. macOS reports sampled cleanup and memory limits.

Every build exercises the installed tool auditor with synthetic traces.
Only Linux supplies actual execve traces. Its untraced sanitizer commands
require a local executable and explicit leak and undefined-behavior checks.
Desktop tool selection and synthetic trace tests cannot establish a complete
record of every program started during a build.

## Build and package disk measurements

The local reusable CI workflows check build and package containment receipts.
The summary reports the sampled peak and bytes still allocated at job exit.
Both are measured before runner cleanup. A missing receipt, wrong profile,
invalid counts, incomplete job or violation of the 8 GiB containment limit
fails the check. Partial measurements from a failed job remain diagnostic.

For static builds, take the largest of three successful receipts. Allow 25%
for sampled peak and 10% for retention and round each up to 32 MiB. Preserve
the tighter existing Linux x64 package limits. Peak and retained maxima were
equal in the Linux and Intel Mac receipts. Replay used [#383](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51497524481),
[#384](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51497566545)
and [#385](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51497564265),
substituting [#381](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51497503737)
for the queued #385 Intel Mac build.

| Contained job | Maximum bytes | Peak MiB | Retained MiB |
| --- | ---: | ---: | ---: |
| Linux x64 build | 588300288 | 704 | 640 |
| Linux x64 package | 421994496 | 448 | 416 |
| Linux ARM64 build | 526508032 | 640 | 576 |
| Linux ARM64 package | 447041536 | 544 | 480 |
| macOS x64 build | 358219776 | 448 | 384 |
| macOS x64 package | 201777152 | 256 | 224 |

The macOS x64 package series uses successful package jobs at
[dev 76c2e49a](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51474259189/job/159092830117),
[#377](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51489368661/job/159166737011) and
[#378](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51489369611/job/159150112846).

The Windows limits use three completed jobs per profile and
architecture. The table lists runs in order of increasing revision date.

| Target | Recorded jobs | Peak bytes | Retained bytes | Peak MiB limit | Retained MiB limit |
|---|---|---:|---:|---:|---:|
| Windows x64 | [1](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51529295278/job/159251682936), [2](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51538062930/job/159280130475), [3](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51543774438/job/159300584175) | 365419088 | 346540584 | 448 | 384 |
| Windows ARM64 | [1](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51529295278/job/159251683177), [2](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51538062930/job/159280130420), [3](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51543774438/job/159300584219) | 330946728 | 310875264 | 416 | 352 |
| Windows x64 package | [1](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51529295278/job/159266133836), [2](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51543774438/job/159316705332), [3](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51623538038/job/159580718905) | 413989144 | 292561200 | 512 | 320 |
| Windows ARM64 package | [1](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51538062930/job/159288252688), [2](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51543774438/job/159315182289), [3](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51623538038/job/159574291685) | 379703544 | 267004176 | 480 | 288 |

M6 build and package maxima were 382951424 and 231034880 bytes. Its pinned
workflow cannot enforce this new step. The additional hosted ARM64 relocation
job checks its own package receipt. Hosted Mac ARM64 packaging and shared
runtime still need repeated measurements. Post-cleanup retention outside
the Linux consumer campaign remains unverified.

The existing Linux x64 disk workflow separately measures scratch, caches,
bootstrap and consumer costs. Its regression budgets still apply.


## Independent evidence for #370

[PR #353 at 567857eb](https://github.com/Dockpipe-Industries/pipelang/pull/353/commits/567857eb3df18efeeb3364e43910265125d0fe02)
ran the [installed override checks](https://github.com/Dockpipe-Industries/pipelang/blob/567857eb3df18efeeb3364e43910265125d0fe02/workflows/release/assets/scripts/test-installed-overrides.cmake)
on all six targets. Each package log explicitly reports successful local
install, offline edits and pinned rebuild. The fixture uses a path containing
spaces, checks CI refusal, validates snapshot digests and verifies ordinary
references and the pinned build after disabling local selection.

| Native package job | Toolchain selection |
|---|---|
| [Linux x64](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51484105707/job/159118921728) | Ubuntu 24.04 system C++ and LLVM |
| [Linux ARM64](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51484105707/job/159115112532) | Ubuntu 24.04 system C++ and LLVM |
| [macOS x64](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51484105707/job/159151589898) | Apple Clang |
| [macOS ARM64](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51484105707/job/159108861734) | Apple Clang |
| [Windows x64](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51484105707/job/159112588018) | LLVM-MinGW 20260616 UCRT |
| [Windows ARM64](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51484105707/job/159115974918) | LLVM-MinGW 20260616 UCRT |

PR #353 landed in dev at 866aa867. The stack additionally rejects linked
roots and case-changed identities, checks duplicate source names on
case-sensitive volumes and replaces stale receipts after each edit. It
checks the original lock, references, cached blob and materialized source
before returning to a pinned build. Native results for the new cases are
still required on each target. The separate
[macOS x64 language job](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51484105707/job/159151589949)
failed on the first attempt. The [second attempt](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51484105707/attempts/2)
passed all six package jobs again.

## Independent evidence for #54

[All six SDK package jobs](https://github.com/Dockpipe-Industries/pipelang/issues/54#issuecomment-8022184385)
passed on #308 at 69c63f92. That PR landed in dev at e14cc9d2. The new
package check verifies nested settings source names and hashes on all six
targets. Exchange verifies each PipeKit source against the reviewed lock
and binds a copy of the locked project to the installed host. It restores
offline, rejects changed component files and compares the generated Native,
Qt and HTML bindings for both source formats. Linux x64 passed with the
[verified #308 SDK](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51484362348/artifacts/17728760147)
and the three locked files from [PipeKit](https://github.com/Dockpipe-Industries/pipekit/tree/6116b57f65ddcc24ebc226600ea5f74f5df392a2/packages/PipeKit.Controls)
in a network-disabled container. The separate `workflows/packages/settings.yml`
rehearsal also covers the server.

On Linux x64, CI runs `workflows/release/settings.yml` after the headless
exchange. It builds the Native and Qt desktop apps from both source formats
and runs the Native input test under Xvfb for each. Removing the explicit
host binding from a configured consumer must reject the warm build.
Restoring it must allow that build to succeed again.

The local Linux x64 SDK (manifest `702e31fc65a8f08f4c09fb18f45e5390a891578285eee924842fe881c0ac2895`)
passed Native X11 and Qt 6.4.2 X11 input tests for both formats in isolated
containers with networking disabled. These use simulated keyboard and
pointer input. Physical devices, accessibility, HTML interaction and other
native hosts still need independent evidence.

## Diagnostic controls

Each language job runs a clean executable and requires specific diagnostics
from isolated negative controls. A timeout or unrelated failure cannot
substitute for the expected diagnostic. These controls ship only as tests.

| Target | Signed overflow and array bounds | Heap bounds | Leaks |
|---|---|---|---|
| Linux x64 and ARM64 | UBSan | ASan | LSan |
| macOS x64 and ARM64 | UBSan | ASan | Private malloc zone |
| Windows x64 | UBSan | ASan | Private HeapWalk |
| Windows ARM64 | UBSan | UBSan object size | Private HeapWalk |

Linux traces the control build. The fixed diagnostic driver runs outside
ptrace so LSan can inspect the process. The job verifies the reported modes
against the native runner. The Windows ARM64 check detects stores beyond a known allocation size.
It cannot establish arbitrary runtime heap
bounds coverage.
Desktop leak controls allocate one block on an isolated native heap. The
clean case must return to zero and the seeded leak must report exactly one
outstanding allocation before heap teardown. This measures the private heap
only. Whole-process leak detection remains open.

Native language runs at 20476585 verified the private heap control on
[macOS ARM64](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51521570675/job/159229403160),
[Windows x64](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51521570675/job/159239306261)
and [Windows ARM64](https://github.com/Dockpipe-Industries/pipelang/actions/runs/51521570675/job/159239426431).
The ARM64 Windows receipt explicitly reports UBSan known-size heap bounds
and the lack of ASan. These results qualify the named controls only.

## Release arithmetic and polls

The installed compiler compares 28 evaluation boundaries with generated C++
in debug and release. The loop campaign checks overflow, division by zero,
minimum-integer remainder and exhaustion. The integer fold driver reports
one elapsed sample per mode for 80 calls of 4,096 iterations. These are
observations, with no calibrated speed threshold.

A Linux x64 cross-object experiment compared direct and shared poll calls
using LLVM 15, release mode and a hosted method with 400 consecutive
`result = result + input;` assignments. Counts include all relocation
entries reported by llvm-readobj. The Linux x64 baseline already shared
polls. This comparison measures object layout only.

| Target | Baseline relocations | Shared poll relocations | Release choice above 1,024 sites |
|---|---:|---:|---|
| Linux x64 | 439 | 439 | Shared |
| Linux ARM64 | 2442 | 439 | Shared |
| macOS x64 | 2440 | 2441 | Direct |
| macOS ARM64 | 2446 | 2448 | Direct |
| Windows x64 | 2450 | 2451 | Direct |
| Windows ARM64 | 2446 | 2447 | Direct |

ELF can resolve local calls without individual relocations. Mach-O and
COFF retain local call relocations and incur an additional jump. Checked
integer intrinsics and the runtime fallback for exceptional operands use
the same selection rules across targets.

## Installed source debugger

The package job uses LLDB with a fresh SDK and moves the source directory
before loading symbols. The hosted test steps into `CheckInput`, checks
`scenario`, and steps from the declaration to the condition or from the
condition to the selected failure return. The standalone test breaks after an
async wait, checks `index` and `acquired`, and steps to the next list update.
Both require authored source text, stack frames and a successful exit.
Set `PIPELANG_TEST_DEBUGGER=1` to include these checks in local packaging.
The non-interactive M6 rejects LLDB process launches. The hosted macOS
ARM64 relocation job restores the exact M6 SDK by digest and requires
both debugger receipts. The M6 still runs the installed fault checks.

The Linux x64 conditions in `shareStepRelocation` and the hosted register
allocator select code generation optimizations. They do not gate debug
metadata. Linux x64 LLDB 22.1.8 passed both probes. Cross-linked Windows
PDBs are build evidence only. Native desktop and ARM64 execution and
native fault stacks on those hosts remain outstanding for [#96](https://github.com/Dockpipe-Industries/pipelang/issues/96).

The installed fault probe runs the same eight cases in debug and release,
after moving the authored source. It checks complete synchronous and async
frame sequences, optional and result faults, handled and discarded errors,
plain output without tracing, and a successful result. Linux x64 passed
all 16 checks.

For the optional Linux x64 multi-file DAP check, set
`PIPELANG_NATIVE_TOOLCHAIN_PROOF`, the expected `PIPELANG_SDK_SHA256`
manifest digest, a fresh absolute `PIPELANG_DAP_PROOF` directory and the
absolute `PIPELANG_DAP_ADAPTER` path to lldb-dap. With Node, llc and the
system C++ toolchain available, run
`"$DOCKPIPE_BIN" --workflow-file workflows/native.debug/dap.yml`.
The debug probe moves both sources before launch. It checks the caller in
`Entry.pipe`, breaks and steps in `Work.pipe`, reads two locals and checks
that the uninitialized loop index is unavailable. The receipt in `dap.json`
records identities and source locations without paths or values. This
passed with LLDB 22.1.8 on Linux x64. Logical async frames, editor
integration and release-mode inspection remain unqualified.

## Installed profiling for #97

On Linux, select the restored SDK proof via `PIPELANG_NATIVE_TOOLCHAIN_PROOF`
and a fresh absolute `PIPELANG_PROFILE_PROOF`. With Valgrind, jq, llc and
the system C++ toolchain available, run
`"$DOCKPIPE_BIN" --workflow-file workflows/native.debug/profile.yml`.
The language jobs retain the Callgrind and DHAT files, source, executable
and object digests, SDK identity, host, profiler version and overhead report.

The three runs use one executable with embedded debug information. Each
has a 90-second deadline. Callgrind counts inclusive guest instructions,
without periodic sampling. DHAT records underlying heap allocations,
which can differ from logical array sizes because of runtime reuse.
Each wall-time ratio includes job startup. Peak bytes refer to the full
contained process tree. These are observations from a small debug workload.

Linux x64 with Valgrind 3.18.1 reported 3,802,067 instructions for
`Work.Compute`, 70,082 for `Work.Allocate` and 9,144 allocated bytes traced
to `Work.pipe:15`. Desktop profilers and default release symbol attribution
remain unqualified.

## Race control for #97

The language job on Linux and macOS must diagnose a seeded unsynchronized
write and run the installed context publication fixture without a report.
The driver rejects a startup failure even if the exit code matches a race.
Linux selects libtsan.so.2 explicitly. The older libtsan.so.0 on the local
GCC 11 host reported a double lock around the timed wait in `HostGate`.
With libtsan.so.2 the same test completed cleanly and the two-writer
control still reported a data race. The Linux driver selects the existing
fixed-address test layout only for the instrumented children.

The pinned Windows LLVM-MinGW toolchain lacks a TSan runtime. Windows
summaries must state that limit. These probes check the SDK header runtime.
Generated object instrumentation, source CPU and allocation attribution
and a comparable Windows race detector still require separate evidence.

## Signed package exchange

Each package producer exports a disposable public verification key, signed
release, three content-addressed blobs and its SDK identity. Each destination
restores its own verified build bundle. It requires distinct SDK hashes for all selected producers,
the local SDK identity and matching source and metadata digests. It checks
the signature before assembling a fresh local catalog for each producer.
This keeps long runner queues independent of the one-hour catalog lifetime.
The operator directory and private keys stay on the producer.

The consumer rejects an unbound foreign release, checks both hashes after
explicit `--bind-host` and requires `package.offline_miss` on an empty cache.
After installing from the catalog, it moves the catalog and the first receipt
away. The offline restore must write a new zero-download receipt and preserve
the lock. Two projects restore concurrently against the same warm cache.
A client denied the lease must leave its lock intact and write no receipt.
After the owner exits, one retry must succeed. Both receipts must show zero
downloads and zero bytes. Replacing a cached source blob must yield `package.corrupt_blob`
without rewriting the lock. These local catalog checks do not establish
network isolation or loopback failover. Every selected consumer must pass before SDK staging.
The five dev targets exercise 25 combinations. Staging and master add
Intel macOS as both a producer and a consumer. A local Linux x64 exercise with synthetic foreign SDK
identities tests the harness. Only a real six-job run can establish the 36
producer and consumer combinations.
