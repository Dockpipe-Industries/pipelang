#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
scripts=$(cd "$(dirname "$0")" && pwd -P)
elf=${1:?Supply the linked QEMU virt timer ELF}
flat=${2:?Supply its flat binary}
map=${3:?Supply the matching LLD map}
object=${4:?Supply the alarm object}
layout=$(/usr/bin/readelf -W -h -S -l -s "$elf" | awk -f "$scripts/rv32-virt-layout.awk" "$map" -)
read -r offset image code samples unwind padding bss remaining alarmOffset alarmBytes producer <<< "$layout"
if [[ ${object##*/} != "$producer" ]]; then
    echo 'RV32 map names a different alarm object' >&2
    exit 1
fi
section=$(/usr/bin/readelf -WSs "$object" | awk '
    /^ *\[ *[0-9]+\]/ {
        indexNumber = $0
        sub(/\].*$/, "", indexNumber)
        sub(/^ *\[ */, "", indexNumber)
        sub(/^ *\[ *[0-9]+\] +/, "")
        if ($7 ~ /A/) {
            if ($1 == ".text" && $2 == "PROGBITS" && $7 == "AX") {
                textCount++
                textIndex = indexNumber
                offset = $4
                size = $5
            } else {
                exit 1
            }
        }
        if ($2 == "REL" || $2 == "RELA")
            relocated[$(NF - 1)] = 1
    }
    $1 ~ /^[0-9]+:$/ && $1 != "0:" {
        if ($7 == "UND" || $7 == "COM" || $4 == "TLS")
            exit 1
        if ($5 != "LOCAL" || $4 == "FUNC") {
            if ($4 != "FUNC" || $5 != "GLOBAL" || $7 != textIndex ||
                $2 != "00000000" || $8 != "NativeProof.TelemetryAlarm.Alarm.Next")
                exit 1
            functions++
            bytes = $3
        }
    }
    END {
        if (textCount != 1 || functions != 1 || textIndex in relocated)
            exit 1
        print offset, size, bytes
    }') || {
    echo 'Unexpected RV32 alarm object dependencies' >&2
    exit 1
}
read -r textOffset textSize functionBytes <<< "$section"
if (( 16#$textSize != alarmBytes || functionBytes != alarmBytes )); then
    echo 'RV32 alarm contribution size differs from object' >&2
    exit 1
fi
if ! cmp -s -n "$alarmBytes" -i "$((16#$textOffset)):$((offset + alarmOffset))" "$object" "$elf"; then
    echo 'RV32 alarm bytes differ from object' >&2
    exit 1
fi
if [[ $(wc -c < "$flat") -ne "$image" ]]; then
    echo 'RV32 flat image length differs from ELF' >&2
    exit 1
fi
if ! cmp -s -n "$image" -i "$offset:0" "$elf" "$flat"; then
    echo 'RV32 flat image bytes differ from ELF' >&2
    exit 1
fi
if ! cmp -s -n "$padding" -i "$((code + samples)):0" "$flat" /dev/zero; then
    echo 'RV32 alignment padding differs' >&2
    exit 1
fi
# The same state sequence can arise from different samples on either side
# of a threshold. Check the input bytes independently of the UART output.
read -r -a readings < <(od -An -v -tu1 -j "$code" -N "$samples" "$flat")
if [[ ${readings[*]} != '0 79 80 79 81 80 70 60 59 80 80 0' ]]; then
    echo 'RV32 telemetry readings differ from the frozen inputs' >&2
    exit 1
fi

# Pin the assembler fixture, including its relocation records. This object
# has .text.start at file offset 64 and nine address pairs plus one call.
timer="$(dirname "$object")/timer.o"
timerDigest=$(sha256sum < "$timer" | cut -d ' ' -f1)
expectedTimer=5677321d9c0bb41f7fd076fe4238df7ad39c506a597de080af67e6947204f821
if [[ $alarmOffset != 900 || $timerDigest != "$expectedTimer" ]]; then
    echo 'Review RV32 timer object and relocation sites' >&2
    exit 1
fi
{
    od -An -v -tu1 -j64 -N900 "$timer"
    od -An -v -tu1 -N900 "$flat"
} | awk -v bss="$image" -v samples="$code" -f "$scripts/rv32-virt-relocations.awk"

printf 'image=%d code=%d samples=%d unwind=%d padding=%d bss=%d reservedStack=4096 freeGap=%d\n' \
    "$image" "$code" "$samples" "$unwind" "$padding" "$bss" "$remaining"
