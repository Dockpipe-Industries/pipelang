#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
scripts=$(cd "$(dirname "$0")" && pwd -P)
checker="$scripts/rv32-alarm-frame.awk"

# Wrap each fragment in the release prologue and epilogue. Do not execute it.
inspect() {
    local fragment=$1
    printf '\x41\x11%b\x41\x01\x82\x80' "$fragment" |
        od -An -v -tu1 | awk -v expected="$2" -f "$checker"
}
reject() {
    local label=$1
    local diagnostic
    if diagnostic=$(inspect "$2" "$3" 2>&1); then
        echo "Accepted invalid alarm fragment $label" >&2
        exit 1
    fi
    grep -F "$4" <<< "$diagnostic"
}

inspect '\x2a\xc0\x02\x45' 10 | grep -F 'stackBytes=16 stores=1 loads=1 returns=1'
reject call '\x09\x20' 8 'unexpected compressed instruction'
reject indirect-call '\x02\x95' 8 'unexpected compressed instruction'
reject early-return '\x82\x80' 8 'return with live frame'
reject uninitialized '\x02\x45' 8 'load outside initialized frame'
reject overflow '\x2a\xc8' 8 'out-of-frame store'
reject loop '\x01\xa0' 8 'branch escapes leaf or does not advance'
reject external '\x21\xa0' 8 'branch escapes leaf or does not advance'
reject half-instruction '\x11\xc1\x13\x45\x25\x00' 12 'branch into wide instruction'
reject partial-store '\x11\xc1\x2a\xc0\x02\x45' 12 'load outside initialized frame'
reject tls-register '\x13\x45\x12\x00' 10 'non-argument arithmetic register'
reject atomic '\x2f\x25\xb5\x00' 10 'unexpected wide instruction'
