#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
emulator=${1:?Supply qemu-system-aarch64}
kernel=${2:?Supply the ARM64 kernel Image}
emulator=$(realpath -e -- "$emulator")
kernel=$(realpath -e -- "$kernel")
initrd=${3:?Supply the generated guest.gz}
initrd=$(realpath -e -- "$initrd")
proof=${4:?Supply a fresh absolute output path}
printf '%s  %s\n' ee556360297b33ae5b6f5bcd730a5e6ddebdf7090d9543ad89ae2b85cb716ab2 "$kernel" | sha256sum --check --status
mkdir "$proof"
cd "$proof"
sha256sum "$emulator" "$kernel" "$initrd" > inputs.sha256
"$emulator" --version > version.log
for mode in static shared; do
    for profile in debug release; do
        for step in restricted stopped full restarted supervised interrupted; do
            echo "PL-PORT $mode-$profile $step"
        done
    done
done > expected
echo 'PL-PORT guest completed' >> expected
for boot in first second; do
    timeout -k 2 80 "$emulator" -machine virt -cpu cortex-a72 -accel tcg -m 384M -smp 1 \
        -nodefaults -no-reboot -display none -serial stdio -nic none \
        -kernel "$kernel" -initrd "$initrd" \
        -append 'console=ttyAMA0 rdinit=/init panic=1 quiet pipelang_service_guest' > "$boot.serial" 2>&1
    tr -d '\r' < "$boot.serial" | grep '^PL-PORT ' > "$boot.events"
    cmp expected "$boot.events"
    grep -Fq 'reboot: Power down' "$boot.serial"
    test "$(grep -c 'No space left on device' "$boot.serial")" = 4
    if grep -Eq 'Kernel panic|Oops:|BUG:|FAILED' "$boot.serial"; then
        exit 1
    fi
done
sha256sum --check --status inputs.sha256
