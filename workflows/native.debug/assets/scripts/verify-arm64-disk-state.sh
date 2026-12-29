#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Run after the emulator exits. No loop device, repair or host mount.
set -euo pipefail
export LC_ALL=C
disk=${1:?Supply the recovered service.raw file}
proof=${2:?Supply a fresh output directory}
test -f "$disk"
test ! -L "$disk"
test "$(stat -c %s "$disk")" = 33554432
mkdir "$proof"
sha256sum "$disk" > "$proof/disk.sha256"
e2fsck -fn "$disk" > "$proof/filesystem.log" 2>&1
for name in static-debug static-release shared-debug shared-release; do
    debugfs -R "cat /service/$name/data/state" "$disk" > "$proof/$name.final" 2> "$proof/$name.log"
    printf 'stopped second' | cmp - "$proof/$name.final"
done
sha256sum --check --status "$proof/disk.sha256"
