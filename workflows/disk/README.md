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
