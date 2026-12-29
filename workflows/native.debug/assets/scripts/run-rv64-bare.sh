#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Run only locally built test images in a bounded offline software emulator.
set -euo pipefail
build=$1
emulator=$2
proof=$3
mkdir "$proof"
(cd "$build" && sha256sum --check --status images.sha256)
cd "$proof"
sha256sum "$emulator" > emulator.sha256
execute() {
    local image=$1 floating=$2 expected=$3 status=0
    local uart="$image-$floating.uart"
    timeout 8 "$emulator" -machine virt -smp 1 -m 32M -bios none -nodefaults -nic none \
        -cpu "rv64,f=$floating,d=false,zfa=false,zfh=false,zfhmin=false" \
        -display none -monitor none -serial "file:$uart" -kernel "$build/$image.elf" || status=$?
    printf '%s F=%s exit=%d expected=%d\n' "$image" "$floating" "$status" "$expected" | tee -a runs.log
    test "$status" = "$expected"
    if [[ "$expected" == 0 ]]; then
        printf '001012220120' | cmp - "$uart"
    else
        test ! -s "$uart"
    fi
}
for profile in debug release; do
    execute "$profile-start" true 0
    execute "$profile-start" false 2
    execute "$profile-broken" true 1
done
(cd "$build" && sha256sum --check --status images.sha256)
