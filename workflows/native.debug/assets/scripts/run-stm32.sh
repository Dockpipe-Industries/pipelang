#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# STM32F405 simulation of an F401 image. USART2 captures software state.
set -euo pipefail
export LC_ALL=C
build=$1
emulator=$2
proof=$3
mkdir "$proof"
cd "$proof"
sha256sum "$emulator" > simulator.sha256
"$emulator" --version > version.txt
(cd "$build" && sha256sum --check --status images.sha256)

boot() {
    local image=$1 name=$2
    # Request a clean stop after the record. Timeout is always an error.
    {
        for _ in {1..200}; do
            if [[ -s "$name.uart" ]] && [[ $(wc -l < "$name.uart") -gt 0 ]]; then
                break
            fi
            sleep 0.02
        done
        printf 'quit\n'
    } | timeout 7 "$emulator" -machine netduinoplus2 -nodefaults -display none \
        -monitor stdio -serial none -serial "file:$name.uart" -icount shift=0,sleep=off \
        -d int -D "$name.interrupts" -kernel "$image" > "$name.monitor" 2>&1
    grep -q 'taking pending nonsecure exception 15$' "$name.interrupts"
    if grep -Eq 'taking pending nonsecure exception [3-6]$' "$name.interrupts"; then
        exit 1
    fi
}

for profile in debug release; do
    for variant in bare rtos broken pool leak guard; do
        for format in elf bin; do
            name="$variant-$profile-$format"
            boot "$build/$variant-$profile.$format" "$name"
            if [[ $variant == rtos || $variant == broken ]]; then
                grep -q 'taking pending nonsecure exception 11$' "$name.interrupts"
                grep -q 'taking pending nonsecure exception 14$' "$name.interrupts"
            fi
            reset=$(od -An -j4 -N4 --endian=little -tx4 "$build/$variant-$profile.bin")
            printf -v vector 'Loaded reset SP 0x20018000 PC 0x%x from vector table' "$((16#${reset// /}))"
            grep -Fxq "$vector" "$name.interrupts"
            ticks=$(grep -c 'taking pending nonsecure exception 15$' "$name.interrupts")
            minimum=12
            case "$variant" in
                broken) minimum=6 ;;
                pool|guard) minimum=13 ;;
                leak) minimum=1 ;;
                rtos) minimum=18 ;;
            esac
            ((ticks >= minimum))
            case "$variant" in
                bare) printf 'B001012220120\n' | cmp - "$name.uart" ;;
                pool)
                    grep -Exq 'PDE001012220120I\|[0-9]{3}' "$name.uart"
                    test "$(wc -l < "$name.uart")" = 1
                    used=$(cut -d '|' -f2 "$name.uart")
                    ((10#$used > 0 && 10#$used <= 512 && 10#$used % 4 == 0))
                    ;;
                guard) printf 'PDE001012220120I!09112\n' | cmp - "$name.uart" ;;
                leak) printf 'P!09103\n' | cmp - "$name.uart" ;;
                broken) printf 'R001012!09001\n' | cmp - "$name.uart" ;;
                rtos)
                    test "$(wc -l < "$name.uart")" = 1
                    grep -Exq 'R001012\|001012220120\|[0-9]{5},[0-9]{5},[0-9]{5}' "$name.uart"
                    awk -F '[|,]' '
                        NF != 5 || NR != 1 { exit 1 }
                        {
                            for (i = 3; i <= 5; ++i)
                                if ($i <= 0 || $i > 896 || $i % 4 != 0)
                                    exit 1
                        }
                    ' "$name.uart"
                    ;;
            esac
            printf '%s %s\n' "$name" "$(<"$name.uart")" | tee -a runs.log
        done
        cmp "$variant-$profile-elf.uart" "$variant-$profile-bin.uart"
    done
done
(cd "$build" && sha256sum --check --status images.sha256)
