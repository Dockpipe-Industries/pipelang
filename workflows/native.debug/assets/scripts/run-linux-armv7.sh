#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

build=$1
emulator=$2
proof=$3
mkdir "$proof"
cd "$proof"
sha256sum "$emulator" > emulator.sha256
"$emulator" --version > emulator.version
(cd "$build" && sha256sum --check --status artifacts.sha256)
for profile in debug release; do
    sha256sum "$build/$profile" > "$profile.sha256"
    for attempt in 1 2; do
        timeout 10 "$emulator" -cpu cortex-a7 "$build/$profile" > "$profile-$attempt.out" 2> "$profile-$attempt.err"
        test ! -s "$profile-$attempt.err"
        printf '001012220120\n' | cmp - "$profile-$attempt.out"
    done
    sha256sum --check --status "$profile.sha256"
    status=0
    timeout 10 "$emulator" -cpu cortex-a7 "$build/$profile-base-pcs" \
        > "$profile-base-pcs.out" 2> "$profile-base-pcs.err" || status=$?
    printf '%s\n' "$status" > "$profile-base-pcs.status"
    test "$status" -eq 11
    test ! -s "$profile-base-pcs.out"
    test ! -s "$profile-base-pcs.err"
    echo "ARMv7 QEMU user-mode $profile passed twice"
done
sha256sum --check --status emulator.sha256
(cd "$build" && sha256sum --check --status artifacts.sha256)
