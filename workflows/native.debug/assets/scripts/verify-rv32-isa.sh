#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
scripts=$(cd "$(dirname "$0")" && pwd -P)
mode=${1:?Supply scalar or timer}
image=${2:?Supply the RV32 object or timer ELF}
case "$mode" in
    scalar) type=REL ;;
    timer) type=EXEC ;;
    *) exit 1 ;;
esac
section=$(/usr/bin/readelf -W -h -S -s "$image" | awk -v expected="$type" '
    $1 == "Class:" { width = ($2 == "ELF32") }
    $1 == "Data:" { little = /little endian/ }
    $1 == "Type:" { kind = ($2 == expected) }
    $1 == "Machine:" { architecture = ($2 == "RISC-V") }
    $1 == "Flags:" { abi = ($2 == "0x1," && /soft-float ABI/) }
    /^ *\[ *[0-9]+\]/ {
        sub(/^ *\[ *[0-9]+\] +/, "")
        if ($7 ~ /X/) {
            executable++
            if ($1 == ".text" && $2 == "PROGBITS" && $7 == "AX") {
                address = $3
                offset = $4
                size = $5
            }
        }
    }
    $4 == "FUNC" && $5 == "GLOBAL" && $8 == "NativeProof.TelemetryAlarm.Alarm.Next" {
        functions++
        start = $2
        bytes = $3
    }
    expected == "EXEC" && ($8 == "timer_interrupt" || $8 == "restore" || $8 == "verify") {
        if ($8 in symbols)
            exit 1
        symbols[$8] = $2
    }
    END {
        if (!width || !little || !kind || !architecture || !abi || executable != 1 || offset == "")
            exit 1
        if (expected == "EXEC" && functions != 1)
            exit 1
        print offset, size, address, start, bytes, symbols["timer_interrupt"], symbols["restore"], symbols["verify"]
    }
')
read -r offset size address start bytes interrupt restore verify <<< "$section"
[[ "$offset" =~ ^[[:xdigit:]]{1,8}$ && "$size" =~ ^[[:xdigit:]]{1,8}$ ]]
length=$((16#$size))
((length > 0 && length <= 65536))
scalar_start=0
if [[ "$mode" == timer ]]; then
    [[ "$address" == 80000000 && "$start" =~ ^[[:xdigit:]]{8}$ && "$bytes" =~ ^[1-9][0-9]*$ ]]
    scalar_start=$((16#$start - 16#$address))
    ((scalar_start > 0 && scalar_start + bytes == length))
fi
od -An -v -tu1 -j "$((16#$offset))" -N "$length" "$image" |
    awk -v mode="$mode" -v lengthBytes="$length" -v scalarStart="$scalar_start" -f "$scripts/rv32-scalar-isa.awk"
if [[ "$mode" == timer ]]; then
    for symbol in "$interrupt" "$restore" "$verify"; do
        [[ "$symbol" =~ ^[[:xdigit:]]{8}$ ]]
    done
    od -An -v -tu1 -j "$((16#$offset))" -N "$scalar_start" "$image" |
        awk -v handler="$((16#$interrupt - 16#$address))" -v restore="$((16#$restore - 16#$address))" \
            -v verify="$((16#$verify - 16#$address))" -v alarm="$scalar_start" -f "$scripts/rv32-interrupt-frame.awk"
    od -An -v -tu1 -j "$((16#$offset + scalar_start))" -N "$bytes" "$image" |
        awk -v expected="$bytes" -f "$scripts/rv32-alarm-frame.awk"
fi
