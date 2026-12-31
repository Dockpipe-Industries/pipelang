#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
tools=$1
core=$2
input=$3
proof=$4
variant="$tools/core/variants/MINIMA"
prefix="$tools/gcc/bin/arm-none-eabi"
(cd "$core" && sha256sum --check --status core.sha256)
export PATH="$tools/gcc/bin:$PATH"
mkdir "$proof"
cd "$proof"
link() {
    local name=$1 object=$2
    shift 2
    "$prefix-g++" "$@" -Wl,--gc-sections --specs=nosys.specs -mcpu=cortex-m4 -mfloat-abi=hard \
        -mfpu=fpv4-sp-d16 -o "$name.elf" -L"$variant" -T"$variant/fsp.ld" \
        "$core/adapter.o" "$core/samples.o" "$object" "$core/variant.o" "$core"/variant-*.o \
        -Wl,--whole-archive -Wl,--start-group "$variant/libs/libfsp.a" "$core/core.a" \
        -Wl,--no-whole-archive --specs=nano.specs -lstdc++ -lsupc++ -lm -lc -lgcc -lnosys \
        -Wl,--end-group "-Wl,-Map,$name.map"
}
sha256sum "$input/"{debug,release,soft}.o "$variant/fsp.ld" "$variant/memory_regions.ld" \
    "$variant/libs/libfsp.a" "$prefix-"{g++,ld,objcopy,objdump,nm} > inputs.sha256
for profile in debug release; do
    readelf -AW "$input/$profile.o" > "$profile.attributes"
    grep -Eq 'Tag_ABI_VFP_args: VFP registers' "$profile.attributes"
    link "$profile" "$input/$profile.o"
    "$prefix-size" "$profile.elf" | tee "$profile.size"
    "$prefix-objcopy" -O binary -j .text -j .data "$profile.elf" "$profile.bin"
    "$prefix-nm" -n "$profile.elf" > "$profile.symbols"
    "$prefix-objdump" -d "$profile.elf" > "$profile.asm"
    readelf -AhlW "$profile.elf" > "$profile.headers"
    "$prefix-nm" -u "$profile.elf" > "$profile.undefined"
    test ! -s "$profile.undefined"
    grep -Fq 'hard-float ABI' "$profile.headers"
    grep -Fq 'Tag_ABI_VFP_args: VFP registers' "$profile.headers"
    "$prefix-objdump" -h "$profile.elf" > "$profile.sections"
    read -r text_address data_load data_size < <(awk '
        $2 == ".text" { text = $5 }
        $2 == ".data" { print text, $5, $3 }
    ' "$profile.sections")
    test "$text_address" = 00004000
    read -r stack entry < <(od -An -N8 --endian=little -tu4 "$profile.bin")
    reset=$(awk '$3 == "Reset_Handler" {print $1}' "$profile.symbols")
    test "$stack" = "$((0x20007f00))"
    test "$entry" = "$((16#$reset + 1))"
    size=$(wc -c < "$profile.bin")
    test "$size" = "$((16#$data_load + 16#$data_size - 0x4000))"
    ((size <= 0x40000 - 0x4000 && entry >= 0x4001 && entry < 0x4000 + size))
    awk '
        /^[[:xdigit:]]+ <.*>:/ { caller = $2 }
        /[[:space:]](bl|b.w)[[:space:]]/ {
            if (caller == "<Reset_Handler>:" && $NF == "<main>") reset++
            if (caller == "<main>:" && $NF == "<hal_entry>") hal++
            if (caller == "<hal_entry>:" && $NF == "<_Z12arduino_mainv>") core++
            if (caller == "<_Z12arduino_mainv>:") {
                if ($NF == "<initVariant>") init = NR
                if ($NF == "<setup>") setup = NR
                if ($NF == "<loop>") loop = NR
            }
            if (caller == "<setup>:" && $NF == "<pinMode>") output++
            if (caller == "<loop>:" && $NF == "<NativeProof.TelemetryAlarm.Alarm.Next>") alarm = NR
            if (caller == "<loop>:" && $NF == "<digitalWrite>") writePin = NR
        }
        END {
            if (!(reset && hal && core && init && init < setup && setup < loop &&
                  output && alarm && alarm < writePin))
                exit 1
        }
    ' "$profile.asm"
    printf '%s flash=%d stack=0x%x entry=0x%x\n' "$profile" "$size" "$stack" "$entry" | tee -a layout.log
    sha256sum "$profile.bin" "$profile.elf" >> images.sha256
done
# Preserve the actual program and symbols. Change only the ARM attribute record.
llvm-objcopy --dump-section .ARM.attributes=soft.attributes "$input/soft.o"
llvm-objcopy --update-section .ARM.attributes=soft.attributes "$input/release.o" soft-alarm.o
for image in "$input/release.o" soft-alarm.o; do
    llvm-objcopy --dump-section .text=code "$image"
    sha256sum code >> code.sha256
done
test "$(sort -u code.sha256 | wc -l)" = 1
if link incompatible soft-alarm.o > soft.log 2>&1; then
    echo "Unexpected soft-float link" >&2
    exit 1
fi
grep -F 'uses VFP register arguments' soft.log
if grep -Fq 'undefined reference' soft.log; then
    exit 1
fi
# The Arduino core depends on allocation even with USB disabled. Fail if
# that assumption changes so this profile is reviewed before reuse.
if link no-heap "$input/release.o" -Wl,--wrap=malloc > no-heap.log 2>&1; then
    echo "Re-evaluate the allocation contract for this core" >&2
    exit 1
fi
grep -F 'undefined reference' no-heap.log | grep -F '__wrap_malloc'
awk '
    /^[[:xdigit:]]+ <.*>:/ { caller = $2 }
    /[[:space:]](bl|b.w)[[:space:]]/ {
        if (caller == "<_Z12arduino_mainv>:" && $NF == "<_Z8startAgtv>") start++
        if (caller == "<_Z8startAgtv>:" && $NF ~ /^<_ZN8FspTimer5begin/) timer++
        if (caller ~ /^<_ZN8FspTimer5begin/ && $NF == "<_Znwj>") allocate++
        if (caller == "<_Znwj>:" && $NF == "<malloc>") heap++
        if ($NF == "<malloc>" || $NF == "<_Znwj>" || $NF == "<_sbrk>")
            print caller, $0
    }
    END { if (!(start && timer && allocate && heap)) exit 1 }
' release.asm > allocations.log
sha256sum --check --status inputs.sha256 images.sha256
(cd "$core" && sha256sum --check --status core.sha256)
