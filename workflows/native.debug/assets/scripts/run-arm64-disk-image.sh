#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
emulator=${1:?Supply qemu-system-aarch64}
kernel=${2:?Supply the ARM64 kernel Image}
emulator=$(realpath -e -- "$emulator")
kernel=$(realpath -e -- "$kernel")
image=${3:?Supply the fresh scratch image directory}
image=$(realpath -e -- "$image")
proof=${4:?Supply a fresh absolute output directory}
printf '%s  %s\n' ee556360297b33ae5b6f5bcd730a5e6ddebdf7090d9543ad89ae2b85cb716ab2 "$kernel" | sha256sum --check --status
mkdir "$proof"
cd "$proof"
test -f "$image/service.raw"
test ! -L "$image/service.raw"
test "$(stat -c %s "$image/service.raw")" = 33554432
# The emulator writes only a private copy. Never attach a host device.
cp --reflink=auto "$image/service.raw" service.raw
sha256sum "$emulator" "$kernel" "$image/disk.gz" "$image/service.raw" > inputs.sha256
common=("$emulator" -machine virt -cpu cortex-a72 -accel tcg -m 384M -smp 1
    -nodefaults -no-reboot -display none -nic none
    -drive "file=service.raw,if=none,id=storage,format=raw,cache=writeback"
    -device "virtio-blk-device,drive=storage" -kernel "$kernel" -initrd "$image/disk.gz")
cmdline='console=ttyAMA0 rdinit=/disk-init panic=1 quiet pipelang_service_guest'
for phase in seed interrupt recover; do
    serial="$phase.serial"
    boot=("${common[@]}" -serial "file:$serial" -append "$cmdline service_phase=$phase")
    if [[ $phase == interrupt ]]; then
        mkfifo control
        exec 3<>control
        timeout -k 2 60 "${boot[@]}" -monitor stdio <&3 > monitor.log 2>&1 &
        vm=$!
        for ((poll = 0; poll < 2000; poll++)); do
            if [[ -f $serial ]] && grep -Fq 'PORT-DISK interrupt synced-active' "$serial"; then
                break
            fi
            if ! kill -0 "$vm" 2>/dev/null; then
                break
            fi
            sleep 0.02
        done
        printf 'quit\n' >&3
        wait "$vm"
        exec 3>&-
        grep -Fq 'PORT-DISK interrupt synced-active' "$serial"
        if grep -Eq 'Power down|unmounted|Kernel panic' "$serial"; then
            exit 1
        fi
    else
        timeout -k 2 60 "${boot[@]}" -monitor none > "$phase.log" 2>&1
        grep -Fq 'reboot: Power down' "$serial"
    fi
    {
        if [[ $phase == recover ]]; then
            for name in static-debug static-release shared-debug shared-release; do
                echo "PORT-DISK readonly $name"
            done
        fi
        for name in static-debug static-release shared-debug shared-release; do
            if [[ $phase == recover ]]; then
                echo "PORT-DISK recover $name unclean-refused"
            fi
            echo "PORT-DISK $phase $name"
        done
        if [[ $phase == interrupt ]]; then
            echo 'PORT-DISK interrupt synced-active'
        else
            echo "PORT-DISK $phase unmounted"
        fi
    } > "$phase.expected"
    tr -d '\r' < "$serial" | grep '^PORT-DISK ' > "$phase.events"
    cmp "$phase.expected" "$phase.events"
    if grep -Eq 'Kernel panic|Oops:|BUG:|FAILED|EXT4-fs error' "$serial"; then
        exit 1
    fi
    sha256sum service.raw > "$phase.disk.sha256"
    cat "$phase.events"
done
sha256sum --check --status inputs.sha256
