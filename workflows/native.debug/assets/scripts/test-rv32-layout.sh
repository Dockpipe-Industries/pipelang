#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Use saved ELF and flat outputs only. Never execute the candidate images.
set -euo pipefail
export LC_ALL=C
scripts=$(cd "$(dirname "$0")" && pwd -P)
images=${1:?Supply the timer proof directory}
scratch=${2:?Supply a new scratch directory}
mkdir "$scratch"
for profile in debug release; do
    bash "$scripts/verify-rv32-layout.sh" "$images/$profile.elf" "$images/$profile.bin" \
        "$images/$profile.map" "$images/$profile.o"
    bash "$scripts/verify-rv32-uart.sh" "$images/$profile.uart" "$images/$profile.elf"
    cmp "$images/$profile.uart" "$images/$profile.raw.uart"
done
cmp "$images/release.uart" "$images/restart.uart"
printf '001012220120' | cmp - "$images/broken.uart"

reject() {
    local expected=$1
    shift
    if "$@" > "$scratch/log" 2>&1; then
        echo "Missing layout rejection for $expected" >&2
        exit 1
    fi
    grep -F "$expected" "$scratch/log"
}

elf="$images/release.elf"
flat="$images/release.bin"
map="$images/release.map"
object="$images/release.o"

# In the LLVM 18 DWARF v4 fixture, default_is_stmt is byte 12 of the
# line unit. Change only that flag. The executable text stays identical.
line_offset=$(/usr/bin/readelf -WS "$elf" | awk '
    {
        for (i = 1; i <= NF; ++i)
            if ($i == ".debug_line")
                print $(i+3)
    }
')
[[ $line_offset =~ ^[[:xdigit:]]+$ ]]
line_start=$((16#$line_offset))
read -r low high < <(od -An -tu1 -j "$((line_start+4))" -N2 "$elf")
[[ $low == 4 && $high == 0 ]]
flag=$((line_start+12))
read -r default_statement < <(od -An -tu1 -j "$flag" -N1 "$elf")
[[ $default_statement == 1 ]]
head -c "$flag" "$elf" > "$scratch/changed-lines.elf"
printf '\000' >> "$scratch/changed-lines.elf"
tail -c "+$((flag+2))" "$elf" >> "$scratch/changed-lines.elf"
reject 'missing statement on line' bash "$scripts/verify-riscv-lines.sh" 32 release \
    "$scripts/../TelemetryAlarm.pipe" "$images/release.o" "$scratch/changed-lines.elf"

sed 's/ [0-9a-f]*  *4 \.text$/ 0  4 .text/' "$map" > "$scratch/stale.map"
reject 'map differs from ELF for .text' bash "$scripts/verify-rv32-layout.sh" "$elf" "$flat" "$scratch/stale.map" "$object"
sed 's/timer.o:(.bss)/heap.o:(.bss)/' "$map" > "$scratch/heap.map"
reject 'wrong map contribution timer.o:(.bss)' bash "$scripts/verify-rv32-layout.sh" \
    "$elf" "$flat" "$scratch/heap.map" "$object"
sed '/timer.o:(.text.start)/a 80000000 80000000 4 4 helper.o:(.text)' "$map" > "$scratch/extra.map"
reject 'unexpected map contribution helper.o:(.text)' bash "$scripts/verify-rv32-layout.sh" \
    "$elf" "$flat" "$scratch/extra.map" "$object"
reject 'map names a different alarm object' bash "$scripts/verify-rv32-layout.sh" \
    "$elf" "$flat" "$map" "$images/debug.o"
headers=$(/usr/bin/readelf -WhS "$object")
sections=$(sed -nE 's/^ *\[ *([0-9]+)\] +/\1 /p' <<< "$headers")
read -r text_index text_offset < <(awk '$2 == ".text" {print $1, $5}' <<< "$sections")
[[ $text_offset =~ ^[[:xdigit:]]+$ && $text_index =~ ^[1-9][0-9]?$ ]]
cp "$object" "$scratch/release.o"
byte=$(od -An -tu1 -j "$((16#$text_offset))" -N1 "$object")
printf '%b' "$(printf '\\%03o' "$((byte ^ 1))")" |
    dd of="$scratch/release.o" bs=1 seek="$((16#$text_offset))" conv=notrunc status=none
reject 'alarm bytes differ from object' bash "$scripts/verify-rv32-layout.sh" \
    "$elf" "$flat" "$map" "$scratch/release.o"
# In ELF32, sh_info at byte 28 of an SHT_RELA header names the section
# being relocated. Redirect debug frame relocations to the code section.
table=$(awk '/Start of section headers:/ {print $5}' <<< "$headers")
stride=$(awk '/Size of section headers:/ {print $5}' <<< "$headers")
relocation=$(awk '$2 == ".rela.debug_frame" {print $1}' <<< "$sections")
[[ $table =~ ^[0-9]+$ && $stride == 40 && $relocation =~ ^[0-9]+$ ]]
cp "$object" "$scratch/release.o"
printf '%b\000\000\000' "$(printf '\\%03o' "$text_index")" |
    dd of="$scratch/release.o" bs=1 seek=$((table + stride * relocation + 28)) conv=notrunc status=none
reject 'Unexpected RV32 alarm object dependencies' bash "$scripts/verify-rv32-layout.sh" \
    "$elf" "$flat" "$map" "$scratch/release.o"
head -c -1 "$flat" > "$scratch/truncated"
reject 'flat image length differs' bash "$scripts/verify-rv32-layout.sh" "$elf" "$scratch/truncated" "$map" "$object"
# Change exactly one byte without relying on the original instruction encoding.
first=$(od -An -tu1 -N1 "$flat")
printf -v replacement '%03o' "$((first ^ 1))"
printf '%b' "\\$replacement" > "$scratch/changed"
tail -c +2 "$flat" >> "$scratch/changed"
reject 'flat image bytes differ' bash "$scripts/verify-rv32-layout.sh" "$elf" "$scratch/changed" "$map" "$object"

# Mutate the captured readelf report independently of the binary comparison.
/usr/bin/readelf -W -h -S -l -s "$elf" > "$scratch/headers"
reject_headers() {
    sed "$1" "$scratch/headers" > "$scratch/candidate"
    reject "$2" awk -f "$scripts/rv32-virt-layout.awk" "$map" "$scratch/candidate"
}
reject_headers '/^ *LOAD .* RW /s/0x00008 /0x10000 /' 'load exceeds image window'
reject_headers '/__stack_bottom$/s/8000f000/8000e000/' 'wrong stack bounds'
reject_headers '/GNU_STACK/d' 'missing or duplicate stack header'
reject_headers '/GNU_STACK/p' 'missing or duplicate stack header'
reject_headers '/^ *LOAD /s/0x1000$/0x1001/' 'wrong load alignment'
reject_headers 's/ cursor$/ missing_cursor/' 'wrong timer state addresses'
reject_headers '/^ *LOAD /s/R E/RWE/' 'unexpected load permissions'
reject_headers 's/\.rodata /\.init_array /' 'unexpected allocated section .init_array'
reject_headers 's/\.rodata /\.eh_frame /' 'unexpected allocated section .eh_frame'
reject_headers '/__bss_end$/s/DEFAULT *[0-9][0-9]*/DEFAULT UND/' 'unresolved symbol __bss_end'
reject_headers 's/ telemetry_samples$/ missing_samples/' 'wrong telemetry input address'

# Change 79 to 78 in both images. The state remains clear, so checking
# either the trace or image agreement alone would miss this change.
layout=$(awk -f "$scripts/rv32-virt-layout.awk" "$map" "$scratch/headers")
read -r offset _ code _ <<< "$layout"
# Change both representations together. Check reset, stack HI20, BSS
# LO12, sample address and the JALR to the compiled alarm respectively.
for site in 0 6 19 371 387; do
    cp "$elf" "$scratch/relocated.elf"
    cp "$flat" "$scratch/relocated.bin"
    byte=$(od -An -tu1 -j "$site" -N1 "$flat")
    printf -v replacement '%03o' "$((byte ^ 1))"
    printf '%b' "\\$replacement" | dd of="$scratch/relocated.elf" bs=1 \
        seek=$((offset + site)) conv=notrunc status=none
    printf '%b' "\\$replacement" | dd of="$scratch/relocated.bin" bs=1 \
        seek="$site" conv=notrunc status=none
    reject "linked instruction differs at byte $site" bash "$scripts/verify-rv32-layout.sh" \
        "$scratch/relocated.elf" "$scratch/relocated.bin" "$map" "$object"
done
cp "$object" "$scratch/release.o"
head -c 900 "$images/timer.o" > "$scratch/timer.o"
reject 'Review RV32 timer object' bash "$scripts/verify-rv32-layout.sh" \
    "$elf" "$flat" "$map" "$scratch/release.o"
# Debug has two bytes of alignment padding after the twelve samples.
debugLayout=$(/usr/bin/readelf -W -h -S -l -s "$images/debug.elf" |
    awk -f "$scripts/rv32-virt-layout.awk" "$images/debug.map" -)
read -r debugOffset debugImage debugCode _ <<< "$debugLayout"
test "$debugImage" -eq "$((debugCode + 14))"
cp "$images/debug.elf" "$scratch/padding.elf"
cp "$images/debug.bin" "$scratch/padding.bin"
printf '\001' | dd of="$scratch/padding.elf" bs=1 seek=$((debugOffset + debugImage - 1)) conv=notrunc status=none
printf '\001' | dd of="$scratch/padding.bin" bs=1 seek=$((debugImage - 1)) conv=notrunc status=none
reject 'alignment padding differs' bash "$scripts/verify-rv32-layout.sh" \
    "$scratch/padding.elf" "$scratch/padding.bin" "$images/debug.map" "$images/debug.o"
cp "$elf" "$scratch/changed.elf"
cp "$flat" "$scratch/changed.bin"
printf '\116' | dd of="$scratch/changed.elf" bs=1 seek=$((offset + code + 1)) conv=notrunc status=none
printf '\116' | dd of="$scratch/changed.bin" bs=1 seek=$((code + 1)) conv=notrunc status=none
reject 'telemetry readings differ' bash "$scripts/verify-rv32-layout.sh" \
    "$scratch/changed.elf" "$scratch/changed.bin" "$map" "$object"

reject_trace() {
    printf '%b' "$1" > "$scratch/changed.uart"
    reject "$2" bash "$scripts/verify-rv32-uart.sh" "$scratch/changed.uart"
}
reject_trace '001012200120\n0090\n' 'UART differs'
reject_trace '001012220120\n0090\nextra' 'UART differs'
reject_trace '001012220120\n0090' 'UART differs'
reject_trace '001012220120\n0091\n' 'impossible stack watermark'
reject_trace '001012220120\n007C\n' 'impossible stack watermark'
reject_trace '001012220120\n1000\n' 'impossible stack watermark'

# A word-aligned reading can still disagree with the linked frames.
reading=$(sed -n '2p' "$images/release.uart")
printf '001012220120\n%04X\n' "$((16#$reading + 16))" > "$scratch/other.uart"
reject 'differs from linked frames' bash "$scripts/verify-rv32-uart.sh" "$scratch/other.uart" "$elf"
reject 'unexpected handler or restore bounds' bash "$scripts/verify-rv32-isa.sh" timer "$images/broken.elf"

# Keep the original files intact. Replace one instruction with a valid
# C.NOP so ISA checks alone would still accept the changed sequence.
reject_frame() {
    local symbol=$1
    local displacement=$2
    local address
    address=$(readelf -Ws "$elf" | awk -v name="$symbol" '$8 == name {print $2}')
    [[ "$address" =~ ^[[:xdigit:]]{8}$ ]]
    cp "$elf" "$scratch/frame.elf"
    printf '\x01\x00' | dd of="$scratch/frame.elf" bs=1 \
        seek=$((offset + 16#$address - 0x80000000 + displacement)) conv=notrunc status=none
    reject "$3" bash "$scripts/verify-rv32-isa.sh" timer "$scratch/frame.elf"
}
reject_frame timer_interrupt 0 'expected 128-byte interrupt frame'
reject_frame timer_interrupt 2 'incorrect save for x1'
reject_frame restore 0 'missing clobber for x1'
reject_frame restore 118 'incorrect restore for x31'
reject_frame restore 120 'expected interrupt frame release'

# Retarget the non-relaxed JALR by two bytes, leaving its opcode intact.
handler=$(readelf -Ws "$elf" | awk '$8 == "timer_interrupt" {print $2}')
[[ "$handler" =~ ^[[:xdigit:]]{8}$ ]]
call_offset=$((offset + 16#$handler - 0x80000000 + 148))
printf '\x97\x00\x00\x00\xe7\x80' | cmp -s -n 6 -i "0:$call_offset" - "$elf"
cp "$elf" "$scratch/call.elf"
read -r immediate < <(od -An -tu1 -j "$((call_offset + 6))" -N 1 "$elf")
printf '%b' "$(printf '\\%03o' "$((immediate ^ 32))")" |
    dd of="$scratch/call.elf" bs=1 seek="$((call_offset + 6))" conv=notrunc status=none
reject 'missing instruction boundary or unique alarm call' bash "$scripts/verify-rv32-isa.sh" timer "$scratch/call.elf"
