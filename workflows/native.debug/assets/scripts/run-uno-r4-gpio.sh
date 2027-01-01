#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Only the GPIO adapter and PipeLang objects are shared with the board image.
set -euo pipefail
export LC_ALL=C
core=$1
input=$2
layout=$3
emulator=$4
proof=$5
assets=$(cd "$(dirname "$0")/.." && pwd -P)
mkdir "$proof"
cd "$proof"
(cd "$core" && sha256sum --check --status core.sha256)
sha256sum "$core/adapter.o" "$core/samples.o" "$input/"{debug,release}.o "$layout" \
    "$emulator" "$assets/uno-r4-gpio.s" "$(command -v llvm-mc)" "$(command -v ld.lld)" > inputs.sha256
assemble=(llvm-mc -triple=thumbv7em-none-eabihf -mcpu=cortex-m4 -filetype=obj)
"${assemble[@]}" "$assets/uno-r4-gpio.s" -o recorder.o
sed 's/81, 80, 70/81, 79, 70/' "$assets/telemetry-samples.s" > changed.s
"${assemble[@]}" changed.s -o changed.o

for variant in original changed; do
    samples="$core/samples.o"
    levels=000001110010
    if [[ $variant == changed ]]; then
        samples=changed.o
        levels=000000000010
    fi
    expected="S0$levels$levels${levels:0:6}S0$levels"
    for profile in debug release; do
        name="$profile-$variant"
        ld.lld -T "$layout" -static recorder.o "$core/adapter.o" "$samples" "$input/$profile.o" -o "$name.elf"
        timeout 8 "$emulator" -machine mps2-an386 -nodefaults -display none -monitor none -serial none \
            -chardev "file,id=test,path=$name.trace" -semihosting-config enable=on,target=native,chardev=test \
            -icount shift=0,sleep=off -kernel "$name.elf" > "$name.log" 2>&1
        printf '%s' "$expected" | cmp - "$name.trace"
        printf '%s %s\n' "$name" "$(<"$name.trace")"
        sha256sum "$name.elf" "$name.trace" >> results.sha256
    done
done
sha256sum --check --status inputs.sha256
(cd "$core" && sha256sum --check --status core.sha256)
