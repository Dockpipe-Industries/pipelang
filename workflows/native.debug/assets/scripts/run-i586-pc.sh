#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Only boot locally built fixtures under the contained runner.
set -euo pipefail
export LC_ALL=C
ulimit -c 0
ulimit -f 4096
build=$1/bare-i586
emulator=$2
proof=$3
mkdir "$proof"
cd "$proof"
sha256sum "$emulator" > emulator.sha256
"$emulator" --version > version
(cd "$build" && sha256sum --check --status artifacts.sha256)

boot() {
    local name=$1 code=$2 count=$3 status=0
    local resumed stack
    resumed=$(awk '$3 == "resumed" {print $1}' "$build/$name.symbols")
    stack=$(awk '$3 == "stack_end" {print $1}' "$build/$name.symbols")
    timeout -k 1 6 "$emulator" -M pc,accel=tcg -cpu pentium -m 16M -smp 1 \
        -nodefaults -no-reboot -nic none -display none -monitor none -serial none \
        -debugcon "file:$name.trace" -device isa-debug-exit,iobase=0xf4,iosize=0x04 \
        -kernel "$build/$name.elf" -d int -D "$name.interrupts" 2> "$name.log" || status=$?
    echo "$status" > "$name.status"
    test "$status" = "$code"
    awk -v resumed="$resumed" -v stack="$stack" -v count="$count" '
        /v=20 e=0000 i=0 cpl=0/ {
            if ($6 != "IP=0008:" resumed || $8 != "SP=0010:" stack)
                exit 1
            frames++
            getline
            if ($0 != "EAX=0000000b EBX=00000016 ECX=00000021 EDX=0000002c")
                exit 1
            getline
            if ($0 != "ESI=00000037 EDI=00000042 EBP=0000004d ESP=" stack)
                exit 1
        }
        END {if (frames != count) exit 1}
    ' "$name.interrupts"
}

for profile in debug release; do
    boot "$profile" 33 12
    test "$(wc -c < "$profile.trace")" = 15
    printf '001012220120\n' | cmp -n 13 - "$profile.trace"
    watermark=$(od -An -tu2 --endian=little -j 13 "$profile.trace" | tr -d ' ')
    test "$watermark" -ge 68
    test "$watermark" -le 256
    echo "$profile 12 IRQ0 frames, $watermark stack bytes"
done
boot broken 35 1
printf '0' | cmp - broken.trace
boot altered 35 3
printf '00' | cmp - altered.trace
(cd "$build" && sha256sum --check --status artifacts.sha256)
