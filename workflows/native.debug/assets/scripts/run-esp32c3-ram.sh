#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# ESP32-C3 direct RAM simulation only. No flash or external devices.
set -euo pipefail
export LC_ALL=C
objects=$1/rv32-c3-none
caller=$2/rv32-c3-none/plain.o
prefix=$3/riscv32-esp-elf
qemu=$4/bin/qemu-system-riscv32
firmware=$4/share/qemu
proof=$5
assets=$(cd "$(dirname "$0")/.." && pwd -P)
mkdir "$proof"
cd "$proof"
(cd "$objects" && sha256sum --check --status objects.sha256)
sha256sum "$qemu" "$firmware/esp32c3-rom.bin" "$caller" "$prefix-"{as,ld} \
    "$assets/esp32c3-ram."{s,ld} "$assets/telemetry-samples.s" > inputs.sha256
"$qemu" -machine help > machines.txt
grep -w esp32c3 machines.txt
mkdir altered
sed 's/0, 79, 80, 79/0, 79, 79, 79/' "$assets/telemetry-samples.s" > altered/telemetry-samples.s
for variant in original altered; do
    samples=$assets
    expected='001012220120 0'
    if [[ "$variant" == altered ]]; then
        samples=$PWD/altered
        expected='000012220120 4'
    fi
    "$prefix-as" -march=rv32imc_zicsr_zifencei -mabi=ilp32 -mno-relax -I "$samples" \
        "$assets/esp32c3-ram.s" -o "$variant.o"
    for profile in debug release; do
        name="$variant-$profile"
        "$prefix-ld" --no-relax -static -T "$assets/esp32c3-ram.ld" "$variant.o" "$caller" \
            "$objects/$profile-"{Select,Legacy,TelemetryAlarm}.o -o "$name.elf"
        "$prefix-readelf" -hl "$name.elf" > "$name.headers"
        # Stop the idle guest through the monitor once a complete line arrives.
        # The outer deadline is always a failure.
        {
            for _ in {1..100}; do
                if [[ -s "$name.uart" ]] && [[ $(wc -l < "$name.uart") -ge 1 ]]; then
                    break
                fi
                sleep 0.02
            done
            printf 'quit\n'
        } | timeout 5 "$qemu" -M esp32c3 -L "$firmware" -display none -nic none \
            -monitor stdio -serial "file:$name.uart" -device "loader,file=$name.elf,cpu-num=0" \
            > "$name.monitor" 2> "$name.stderr"
        printf '%s\n' "$expected" | cmp - "$name.uart"
        sha256sum "$name.elf" "$name.uart" >> results.sha256
        cat "$name.uart"
    done
done
sha256sum --check --status inputs.sha256
