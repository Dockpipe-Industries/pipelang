#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

compiler=$1
llc=$2
linker=$3
emulator=$4
proof=$5
target=${6:-rv32imc-none}
atomics=false
case "$target" in
    rv32imc-none|rv32-c3-none) ;;
    rv32-c6-none) atomics=true ;;
    *) echo "Unexpected RV32 timer target $target" >&2; exit 1 ;;
esac
assets=$(cd "$(dirname "$0")/.." && pwd -P)
llvm=$(dirname "$llc")
mkdir "$proof"
cd "$proof"
assembler=("$llvm/llvm-mc" -I "$assets" -triple=riscv32-unknown-none-elf
    "-mattr=+m,+c,+zicsr" -target-abi=ilp32 -filetype=obj)
link=("$linker" -m elf32lriscv -static -T "$assets/rv32-virt-timer.ld")

boot() {
    local trace=$1
    shift
    timeout 10 "$emulator" -machine virt -smp 1 -m 32M -bios none -nodefaults \
        -cpu "rv32,a=$atomics,f=false,d=false,zawrs=false,zfa=false,zfh=false,zfhmin=false" \
        -display none -monitor none -serial "file:$trace" -icount shift=0,sleep=off "$@"
}

expected=001012220120
printf '%s\n' "$expected" > expected.trace
"${assembler[@]}" "$assets/rv32-virt-timer.s" -o timer.o
for profile in debug release; do
    "$compiler" --llc "$llc" --target "$target" --profile "$profile" --source "$assets/TelemetryAlarm.pipe" \
        --entry NativeProof.TelemetryAlarm.Alarm.Next --interrupt-max-depth 1 --output "$proof/$profile.o"
    "$llvm/llvm-nm" --undefined-only "$profile.o" > "$profile.undefined"
    test ! -s "$profile.undefined"
    bash "$assets/scripts/verify-rv32-isa.sh" scalar "$profile.o" > "$profile.scalar-isa"
    "${link[@]}" "-Map=$profile.map" timer.o "$profile.o" -o "$profile.elf"
    bash "$assets/scripts/verify-rv32-isa.sh" timer "$profile.elf" > "$profile.timer-isa"
    bash "$assets/scripts/verify-riscv-lines.sh" 32 "$profile" "$assets/TelemetryAlarm.pipe" \
        "$profile.o" "$profile.elf" > "$profile.lines"
    "$llvm/llvm-objdump" -d "$profile.elf" > "$profile.disassembly"
    "$llvm/llvm-readobj" --program-headers --sections "$profile.elf" > "$profile.headers"
    "$llvm/llvm-objcopy" -O binary "$profile.elf" "$profile.bin"
    bash "$assets/scripts/verify-rv32-layout.sh" "$profile.elf" "$profile.bin" "$profile.map" \
        "$profile.o" > "$profile.layout"
    cat "$profile.layout"
    sha256sum "$profile.elf" "$profile.bin" >> images.sha256

    boot "$profile.uart" -kernel "$profile.elf"
    bash "$assets/scripts/verify-rv32-uart.sh" "$profile.uart" "$profile.elf"

    # The flat image has no ELF loader to initialize its BSS.
    boot "$profile.raw.uart" -device "loader,file=$profile.bin,addr=0x80000000,force-raw=on"
    cmp "$profile.uart" "$profile.raw.uart"
done

# The interrupted context is checked after the final sample. Check the
# trace as well as the exit code so an emulator startup error cannot pass.
"${assembler[@]}" --defsym=BROKEN_RESTORE=1 "$assets/rv32-virt-timer.s" -o broken.o
"${link[@]}" broken.o release.o -o broken.elf
status=0
boot broken.uart -kernel broken.elf || status=$?
test "$status" = 1
# Only successful register verification emits the newline and watermark.
printf '%s' "$expected" | cmp - broken.uart
boot restart.uart -kernel release.elf
cmp release.uart restart.uart

# Fit in the RAM region but encroach on the stack reservation.
printf '.section .bss\n.space 61440\n' | "${assembler[@]}" -o oversized.o
if "${link[@]}" timer.o release.o oversized.o -o oversized.elf 2>oversized.log; then
    exit 1
fi
grep -F 'RV32 test image overlaps reserved stack' oversized.log
test ! -e oversized.elf
bash "$assets/scripts/test-rv32-layout.sh" "$proof" "$proof/layout-cases"
bash "$assets/scripts/test-rv32-alarm-frame.sh" > "$proof/frame-cases.log"
