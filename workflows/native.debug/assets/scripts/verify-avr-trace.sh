#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
trace=$1
symbols=$2
cpu=$3
case "$cpu" in
    atmega328p)
        call=001020
        first=08fd
        nested=08fb
        top=08ff
        ;;
    atmega2560)
        call=021020
        first=21fc
        nested=21f9
        top=21ff
        ;;
    *) exit 2 ;;
esac

awk -v call="$call" -v first="$first" -v nested="$nested" -v top="$top" '
    NR == FNR {
        if ($3 == "Legacy.Legacy.Echo" || $3 == "observed") {
            if (length($1) != 8 || substr($1, 1, 2) != "00" || ++seen[$3] != 1)
                exit 1
            address[$3] = substr($1, 3)
        }
        next
    }
    /^PC:/ {
        count++
        pc[count] = $2
    }
    count > 0 { snapshot[count] = snapshot[count] $0 "\n" }
    /^SP:/ {
        if (++stacks[count] != 1)
            exit 1
        sp[count] = $2
    }
    /^R\[16\]:/ {
        if (++markers[count] != 1 || $9 != "R[20]:")
            exit 1
        marker[count] = $10
    }
    END {
        # QEMU 10.2.1 logs the same Echo entry twice. Accept exactly
        # one extra record only when the complete snapshots match.
        if (count != 3 && !(count == 4 && snapshot[2] == snapshot[3]))
            exit 1
        if (pc[1] != call || pc[2] != address["Legacy.Legacy.Echo"] || pc[count] != address["observed"])
            exit 1
        if (sp[1] != first || sp[2] != nested || sp[count] != top || marker[count] != "5a")
            exit 1
        for (i = 1; i <= count; i++)
            if (markers[i] != 1 || stacks[i] != 1)
                exit 1
    }
' "$symbols" "$trace"
