# Linux build disk measurements

Run from the repository with the absolute checksum-locked `DOCKPIPE_BIN`.
Use a private parent outside the checkout. Each run exclusively creates a new
directory. Keep its parent and children under your control through completion.

```sh
parent=$(mktemp -d)
export PIPELANG_DISK_ROOT="$parent/native" PIPELANG_DISK_PROFILE=native
"$DOCKPIPE_BIN" --workflow-file workflows/disk/config.yml

export PIPELANG_NATIVE_TOOLCHAIN_PROOF="$parent/native/proof"
for profile in package headless byte-stream; do
    PIPELANG_DISK_ROOT="$parent/$profile" PIPELANG_DISK_PROFILE="$profile" \
        "$DOCKPIPE_BIN" --workflow-file workflows/disk/config.yml
done
```

The native and package profiles invoke the declared build and local relocation
workflows once per fresh root. Measurement leaves checkout pointers unchanged,
including on success. Pass the measured proof explicitly to subsequent jobs.
The installed headless model and byte-stream consumers use sequential
contained CMake builds. Headless pins the selected SDK's CMake package and
checks its cached directory before each build. Each fixture has its own
throwaway Git repository.
Start clean, repeat twice in place, switch to a changed input, then return
to the base branch. Keep the generated build tree across these five phases.
Both versions run their assertions. To interrupt a clean consumer compile,
set `PIPELANG_DISK_SCENARIO=interrupted` with another fresh root. Expect a
nonzero workflow, a timeout in the compiler launcher, and
`proof/interrupted.marker`. A failed configure does not satisfy this test.

On TERM, INT, HUP, a scan failure or an in-flight receipt error, the sampler
requests termination of the child process group and waits for its leader.
A stopped sampler does not prove that
detached systemd units have stopped. Before discarding a cancelled run,
independently verify that its job and unit services have ended using the
receipts and user service manager. Preserve the root if termination cannot
be confirmed. Never infer cleanup permission from a partial measurement.

## Reading the records

* `identity` names the profile, scenario, run path, checkout revision and host.
  `sdk.sha256` identifies the installed input by manifest. The input SDK,
  fixture checkout, runner installation and measurement files are excluded.
* `measurements` gives metric, profile, phase, total allocated bytes, category
  bytes and exit status. Each sample sums GNU find block counts times 512
  across proof, sibling bootstrap, private TMPDIR and XDG cache. Count each
  device and inode once without following links. Totals include directories.
  Categories partition the **same** snapshot. Classification uses path then
  suffix, so embedded symbols remain part of their containing binary.
  Standalone debug companions are separate. Other includes build metadata,
  binaries and unclassified paths. Qualification includes retained test
  fixtures and unit logs. Later phases include all preceding receipts.
* Peak is a sampled lower bound. Scans sleep 200 ms between passes and include
  one final scan after the child exits. Short-lived files can escape a scan.
  The latest in-flight high water mark survives in `partial` on hard stops.
  Only final rows with exit zero count as passing. Keep containment job and
  unit receipts alongside these totals. The contained jobs and units enforce
  the existing 8 GiB limit on regular-file blocks under the private run root,
  including scratch, cache, measurement files and the copied consumer input.
  The runner excludes directory blocks, so the measured total can exceed
  that limit. The source bootstrap monitors the same root with `du` until
  the runner is available. The optional pinned seed archive is copied and
  extracted before containment. The input size and digest do not bound
  extracted allocation. Seed extraction is excluded from the enforcement
  guarantee. Use the default source bootstrap for bounded measurements.
* This measures private generated storage. External tool caches, system
  services, open unlinked files and host free space are outside that boundary.
  Report shared verified package inputs once per cache separately under #221.
  PNP #23 can use these same units and boundaries without reclaiming a lease.
  The compiler benchmark in ../performance continues to own per-trial and
  shipped artifact measurements. Its Linux x64 0639a18 small release executable
  reached 2,478,080 bytes peak and retained across three measured trials.
  That figure excludes the surrounding build job.

These profiles exercise Linux native execution. Windows, macOS, Qt and Wasm
need their own toolchains, filesystem accounting and calibration. A native
headless build does not qualify a view or browser target.

## Installed SDK pilot

Linux x86-64, GCC 11, f4291d7 fixtures on 2026-12-12. This initial run used a
private copy of the earlier #197 SDK, manifest SHA-256
`936c33bdfd5df01df14daea9fdc97e86544072befe33a9dd62a8f2a849e57cd0`.
Both alternate inputs compiled and executed, including the changed public
constant and the larger transfer. All values below are allocated bytes.

| Phase | Headless peak | Headless retained | Stream peak | Stream retained |
| --- | ---: | ---: | ---: | ---: |
| Clean | 692224 | 647168 | 1523712 | 1523712 |
| Repeat | 757760 | 757760 | 2678784 | 2678784 |
| Repeat again | 815104 | 815104 | 3788800 | 3788800 |
| Alternate branch | 1077248 | 872448 | 4898816 | 4898816 |
| Return | 1089536 | 929792 | 6008832 | 6008832 |

The final stream sample included 5,509,120 bytes of qualification data.
Each pass retains a new fixture and its receipts. No-op builds retained
69,632 object bytes throughout. The headless return peak included 176,128
temporary bytes which disappeared by the final scan.

## CI budgets

Set `PIPELANG_DISK_CHECK=on` for the default Linux x86-64 release build.
The POSIX build and package jobs keep the existing contained workload and
publish the records in the job summary, including partial samples when the
runner can still execute the reporting step. If a command fails, measurement
returns that failure before budget evaluation. A killed runner may upload
nothing. The budget check rejects incomplete and unsuccessful series. It
prints the observed total, limit and all category contributions at a breach.
The thresholds apply to totals. A category breakdown alone cannot establish
which component changed without a comparable baseline.

Run `"$DOCKPIPE_BIN" --workflow-file workflows/disk/test.yml` to check equality
and one byte over each limit. The source of truth is
[limits.tsv](assets/scripts/limits.tsv). The initial Linux x86-64 limits use
whole MiB rounded up with room for compiler and filesystem variation.

| Profile | Peak MiB | Retained MiB | Basis |
| --- | ---: | ---: | --- |
| Headless | 2 | 1.5 | Two five-phase runs peaked at 1,089,536 and 1,110,016 bytes. Both retained 929,792. |
| Byte stream | 9 | 8 | Both runs reached 6,008,832 bytes including five independent transfer fixtures. |
| Native | 768 | 704 | Prior #197 clean toolchain job reached 438,439,936 bytes before sibling bootstrap and installed probes. Allow for both probe suites, temporary files and toolchain drift. |
| Package | 448 | 416 | Matched #208 pilot reached 313,540,608 bytes peak and retained over 855 samples. That includes a 25,477,120-byte package and 245,170,176 bytes of qualification output. |

These are initial guardrails for the declared profiles. Recheck against
hosted measurements after toolchain changes. Shared-runtime comparisons,
other architectures and operating systems retain their current workflows
and caps. Keep timing and containment thresholds independent.

## Preview and reclaim

Only use this on a private root you created with the measurement workflow.
Keep exclusive control of its contents and ancestors. Do not supply downloaded
proof trees, mount over paths, run other writers or edit the inventory.
The local digest checks for changes. It cannot authenticate a malicious
writer who can also replace that digest.

```sh
export PIPELANG_DISK_ROOT="$parent/headless"
"$DOCKPIPE_BIN" --workflow-file workflows/disk/cleanup.yml
PIPELANG_DISK_CLEANUP=apply "$DOCKPIPE_BIN" --workflow-file workflows/disk/cleanup.yml
```

Preview is the default. It lists relative allocation in 512-byte blocks per
file and total eligible bytes. Apply reports the change in allocated bytes
under `proof/build`. A second apply should show zero. Filesystem snapshots,
compression or open handles can affect actual free space. The test compares
the private tree on the same filesystem before and after cleanup.

* The workflow creates the root exclusively, locks it, and records its path,
  device and inode identities, entry types and content hashes after a successful
  build or controlled compiler interruption. Interrupted cleanup requires
  `jq` to verify that both the job and compile unit for this run reported
  successful teardown. A hard kill before sealing leaves
  evidence for inspection and cannot authorize cleanup.
* Only generated regular files below the dedicated consumer `proof/build`
  directory are candidates. Native cleanup selects only CMake object files.
  It leaves the installed SDK, tools, packages, receipts, source and external
  caches alone. Package and Linux shared-runtime runs do not issue cleanup
  inventories. The latter contain versioned library symlinks. Keep explicit
  evidence and releases outside the disposable build directory. To retain
  everything, create `$PIPELANG_DISK_ROOT/retain`.
* The workflow refuses redirected roots, symlinks or multiply linked files
  inside the build tree, changed inventory and concurrent workflow ownership.
  Cleanup leaves directory structure intact. After applying, the remaining
  tree is sealed again. Subsequent manual builds invalidate that seal.
* Run `PIPELANG_DISK_ROOT="$parent/acceptance" "$DOCKPIPE_BIN" --workflow-file workflows/disk/qualify.yml`
  with the installed proof selected. This creates four disposable consumers,
  checks budgets on complete series, exercises refusal cases, compares estimates,
  checks idempotence, and configures, builds and executes again in place.

Linux x86-64 qualification using the matched #208 SDK with manifest SHA-256
`cb65648c2dd6cff833130cb603c33196f2fb73aabb75a90c3e3c23ae38556929`
gave the following allocated bytes. The interrupted rows retain a partial
build after an actual compiler timeout. All four rebuilds passed.

| Consumer | Before cleanup | Preview | Reclaimed | Second apply |
| --- | ---: | ---: | ---: | ---: |
| Headless, five phases | 929792 | 565248 | 565248 | 0 |
| Headless, interrupted | 434176 | 323584 | 323584 | 0 |
| Byte stream, five phases | 6008832 | 397312 | 397312 | 0 |
| Byte stream, interrupted | 307200 | 208896 | 208896 | 0 |
