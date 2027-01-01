#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Decode the virt timer success record without running the firmware.
set -euo pipefail
export LC_ALL=C
trace=${1:?Supply a saved virt timer UART capture}
watermark=$(sed -n '2p' "$trace")
if [[ ! $watermark =~ ^[0-9A-F]{4}$ ]] ||
    ! printf '001012220120\n%s\n' "$watermark" | cmp -s - "$trace"; then
    echo 'RV32 UART differs from the expected alarm trace and stack record' >&2
    exit 1
fi

# The stack scan advances one word at a time past an intact bottom guard.
bytes=$((16#$watermark))
if ((bytes < 128 || bytes >= 4096 || bytes % 4 != 0)); then
    echo 'RV32 UART reports an impossible stack watermark' >&2
    exit 1
fi
if (( $# == 2 )); then
    scripts=$(cd "$(dirname "$0")" && pwd -P)
    report=$(bash "$scripts/verify-rv32-isa.sh" timer "$2")
    interrupt=$(sed -n 's/^interruptBytes=\([0-9]*\) .*/\1/p' <<< "$report")
    alarm=$(sed -n 's/^alarmBytes=[0-9]* stackBytes=\([0-9]*\) .*/\1/p' <<< "$report")
    [[ "$interrupt" =~ ^[1-9][0-9]*$ && "$alarm" =~ ^[1-9][0-9]*$ ]]
    if ((bytes != interrupt + alarm)); then
        echo "RV32 watermark $bytes differs from linked frames $interrupt + $alarm" >&2
        exit 1
    fi
fi
printf '%s touched %d bytes of the 4096-byte test stack\n' "$trace" "$bytes"
