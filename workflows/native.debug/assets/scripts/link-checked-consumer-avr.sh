#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
assets=$(cd "$(dirname "$0")/.." && pwd -P)
build=${1:?Supply checked package consumer results}
proof=${2:?Supply a fresh directory}
mkdir "$proof"
for cpu in atmega328p atmega2560; do
    high=8
    if [[ $cpu == atmega2560 ]]; then
        high=33
    fi
    mkdir "$proof/avr-$cpu"
    cd "$proof/avr-$cpu"
    llvm-mc -triple=avr -mcpu="$cpu" --defsym=STACK_HIGH="$high" --defsym=PACKAGE_CONSUMER=1 \
        -filetype=obj "$assets/checked.s" -o startup.o
    llvm-mc -triple=avr -mcpu="$cpu" -filetype=obj "$assets/checked-consumer.s" -o vectors.o
    for profile in debug release; do
        input="$build/avr-$cpu/$profile"
        (cd "$input" && sha256sum --check --status receipt.sha256)
        ld.lld -static --no-undefined --defsym=PACKAGE_CONSUMER=1 -T "$assets/checked.ld" \
            startup.o vectors.o "$input/consumer.o" -Map="$profile.map" -o "$profile.elf"
        llvm-size -A "$profile.elf" > "$profile.size"
        llvm-objcopy -O binary "$profile.elf" "$profile.bin"
        llvm-objcopy -I binary -O ihex "$profile.bin" "$profile.hex"
        sha256sum "$profile.elf" "$profile.bin" "$profile.hex" >> programs.sha256
    done
done
