# PL-PORT qualification dashboard

Open [the local dashboard](../../bin/pl-port/index.html) after importing a completed
qualification bundle. The page works offline. It shows the last imported results
and never starts tests or contacts machines.

## Import a completed gate

On Linux, set `DOCKPIPE_BIN` to the absolute path of the repository-pinned CLI.
The renderer uses Bash, jq, flock and GNU core utilities. From the repository root run

```sh
PL_PORT_BUNDLE=/absolute/path/to/completed-bundle \
PL_PORT_EVIDENCE_ROOT=/absolute/path/to/trusted-review-directory \
    "$DOCKPIPE_BIN" --workflow-file workflows/pl-port-dashboard/config.yml
```

Use a trusted local bundle containing `impact.json`, `expected.json`, `archive.sha256`,
the files named in that manifest, `rejected.txt` and `indices`. The workflow checks
hashes, expected matrix bytes, the rejection sequence, 35 targets, 371 desktop
cells and 1,158 unique operations. It does not rerun qualification or authenticate
the origin of the bundle.

Optional inputs

- `PL_PORT_EVIDENCE_ROOT` copies available linked receipts into the snapshot.
  Paths containing `private`, parent traversals and symbolic links are skipped.
  Each import allows up to 2,048 receipts, 16 MiB per file and 128 MiB total.
  Exceeding a limit rejects the import and removes its incomplete snapshot.
  Omit this variable to keep only the matrix and its gate bundle.
- `PL_PORT_WORKERS` points to a local JSON observation with a `time` string and
  a `jobs` array of objects containing `node`, `phase` and `status` strings.
  Use an empty array and `"locked": true` for a locked observation.
  Worker state is a snapshot and may be older than the matrix.

## Rebuild or test

Leave the import variables unset to verify and rebuild from the saved copy.

```sh
"$DOCKPIPE_BIN" --workflow-file workflows/pl-port-dashboard/config.yml
"$DOCKPIPE_BIN" --workflow-file workflows/pl-port-dashboard/test.yml
```

The test compares the HTML payload with the current matrix and exercises invalid
checksums, duplicate operations and incorrect rejection sequences on copies.
Use **Open JSON** to preview a compatible matrix without changing the saved report.
Preview mode disables receipt links and worker information. **Refresh** reloads the
last rendered page. The viewer follows the system theme and supports 17 languages.

## Storage

Each import retains a separate directory in ignored `bin/pl-port/snapshots/`.
The renderer serializes writers with `flock` and switches `current`, `impact.json`
and `index.html` together by atomically replacing the `.published` symlink.
Readers comparing multiple files should hold a shared lock on `.publish.lock`
throughout the read, as the test workflow does. Preserve symlinks when copying.
The `current` file selects the snapshot for offline rebuilds. Keep the entire
`bin/pl-port/` directory together for working receipt links. Treat it as private.
A snapshot preserves the selected gate archive and linked files, not every
historical build workspace. An ignored directory can still be lost during
checkout removal or a clean build. Keep independent backups of original proofs.
