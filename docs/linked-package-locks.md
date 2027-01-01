# Replaying a linked package build

Use a pinned target description and the same installed SDK for discovery and replay. Supply the linker explicitly as an absolute path. A linked package lock records the invoked filename, the SHA-256 of the resolved executable, the selected entry, the restored source index digest and the full effects coverage setting. The invocation name matters because a single linker binary can provide several drivers. Moving a tool to a different directory preserves this identity when its name and bytes stay the same.

## Migration

1. Keep the earlier lock and its corresponding SDK for historical replay. An object-only lock cannot establish the identity of a linker.
2. With the reviewed project, restored graph, target description, provider inputs and approved linker, run the original offline build with `--print-package-target-lock` in place of the lock and pin arguments. Write standard output to a fresh file. Keep the earlier output until the new build succeeds.
3. Review the new document against the earlier inputs and the intended linker. Confirm the entry, source index and effects coverage. Compute the SHA-256 over the exact emitted bytes.
4. Replay with `--package-target-lock` and `--package-target-lock-sha256`. Check the resulting program against the target's behavior and artifact gates. Do not edit a legacy lock to claim the new evidence.

Ordinary linked companions use `pipelang.package-target-lock.v4`. Checked scalar objects retain v3. Other unlinked objects use v5, which binds the lowering mode, entry, source index and full effects coverage. Regenerate v1 and v2 locks using the original object command without adding a linker. Keep their original SDK for historical replay. Linked unsigned release qualification keeps the `pipelang.package-release-qualification.v1` envelope with additional required binding fields. Regenerate a historical qualification with the reviewed release inputs and replay it using `package verify-release`. The CLI still obtains the executable path from the operator. A legacy document without the binding fails exact replay on this compiler.

This lock does not cover every build input. Record the compiler and SDK, backend, build profile, linker dependencies, link map and program digest separately. A matching linker hash does not verify the services available through the resulting binary. The checks read the executable at admission, before linking and before output publication. They assume a trusted build environment and do not guarantee isolation from concurrent replacement.

## Exported interfaces

Hosted package companions bind the exported symbol, ordered methods, model exports, constructor signature, composition, snapshot, task and object reference settings. Numeric companions record the numeric export symbol. The active host numeric environment and process entry selection are recorded when enabled. An earlier companion that omits a selected setting must be regenerated and reviewed before replay. Existing scalar and default runtime locks retain their format. These identities do not attest to the behavior of an external host.

## Release qualification

Replay restores the process entry mode from the pinned lock. For macOS,
supply absolute operator paths with `--qualification-macos-sysroot` and
`--qualification-dsymutil` alongside the other qualification inputs to
`package verify-release`, `package sign` or `package publish`. The target
description pins the SDK version and deployment floor. The release cannot
select a tool path.

## Numeric package objects

Numeric exports from a restored package graph must provide the selected external symbol. Their emitted objects must have no unresolved external services. Position-independent i686 ELF may refer to the linker-provided _GLOBAL_OFFSET_TABLE_ base. Run the offline regression with the installed SDK, manifest digest, fresh absolute output directory and one or more runtime selectors as arguments to workflows/native.debug/assets/scripts/verify-numeric-package.sh. It exercises two pure model classes across a package boundary. Ordinary static telemetry classes remain outside this numeric projection.
