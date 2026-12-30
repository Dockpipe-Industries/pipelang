#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Link both ABIs. Only ESP32 runs, using the original ESP32 QEMU machine.
set -euo pipefail
export LC_ALL=C
objects=$1
llvm=$2
qemu=$3/bin/qemu-system-xtensa
firmware=$3/share/qemu
proof=$4
interrupt_objects=${5:-}
assets=$(cd "$(dirname "$0")/.." && pwd -P)
mkdir "$proof"
cd "$proof"
sha256sum "$qemu" "$firmware/esp32-v3-rom"*.bin "$llvm/"{clang,clang++,ld.lld,llvm-nm} \
    "$assets/xtensa-"{esp32,esp8266}.{s,ld} "$assets/EspRiscVAbi.cpp" \
    "$assets/telemetry-samples.s" > inputs.sha256
"$qemu" -machine help > machines.txt
grep -w esp32 machines.txt
mkdir altered
sed 's/0, 79, 80, 79/0, 79, 79, 79/' "$assets/telemetry-samples.s" > altered/telemetry-samples.s

for cpu in esp8266 esp32; do
    input="$objects/xtensa-$cpu-none"
    (cd "$input" && sha256sum --check --status objects.sha256)
    options=()
    if [[ -n "$interrupt_objects" ]]; then
        options+=(-DTEST_INTERRUPT_CALLS)
        calls="$interrupt_objects/xtensa-$cpu-none"
        (cd "$calls" && sha256sum --check --status objects.sha256)
    fi
    "$llvm/clang++" "${options[@]}" --target=xtensa-esp-unknown-elf -mcpu="$cpu" -std=c++17 -ffreestanding \
        -fno-exceptions -fno-rtti -O2 -c "$assets/EspRiscVAbi.cpp" -o "$cpu.o" 2> "$cpu.log"
    variants=(original)
    if [[ "$cpu" == esp32 ]]; then
        variants+=(altered)
    fi
    for variant in "${variants[@]}"; do
        samples=$assets
        expected=0
        if [[ "$variant" == altered ]]; then
            samples=$PWD/altered
            expected=4
        fi
        "$llvm/clang" -cc1as -triple xtensa-esp-unknown-elf -target-cpu "$cpu" -I "$samples" \
            -filetype obj "$assets/xtensa-$cpu.s" -o "$cpu-$variant.o"
        for profile in debug release; do
            name="$cpu-$variant-$profile"
            extra=()
            if [[ -n "$interrupt_objects" ]]; then
                extra+=("$calls/$profile.o")
            fi
            "$llvm/ld.lld" -static -T "$assets/xtensa-$cpu.ld" "$cpu-$variant.o" "$cpu.o" \
                "$input/$profile-"{Select,Legacy,TelemetryAlarm}.o "${extra[@]}" -o "$name.elf"
            readelf -hl "$name.elf" > "$name.headers"
            "$llvm/llvm-nm" -u "$name.elf" > "$name.undefined"
            test ! -s "$name.undefined"
            sha256sum "$name.elf" >> images.sha256
            if [[ "$cpu" == esp8266 ]]; then
                continue
            fi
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
            } | timeout 5 "$qemu" -M esp32 -L "$firmware" -display none -nic none \
                -monitor stdio -serial "file:$name.uart" -device "loader,file=$name.elf,cpu-num=0" \
                > "$name.monitor" 2> "$name.stderr"
            printf '%s\n' "$expected" | cmp - "$name.uart"
            cat "$name.uart"
        done
    done
    (cd "$input" && sha256sum --check --status objects.sha256)
done
sha256sum --check --status inputs.sha256
