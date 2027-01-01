#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

mode=$1
target=$2
binary=$3
proof=$4
shift 4

case "$target" in
    windows-x64|windows-arm64) newline=$'\r\n' ;;
    linux-x64|linux-arm64|macos-x64|macos-arm64) newline=$'\n' ;;
    *) echo "Unsupported shared semantics target: $target" >&2; exit 2 ;;
esac
[[ "$binary" == /* && -s "$binary" && ! -L "$binary" && "$proof" == /* ]]
digest=$(sha256sum < "$binary" | cut -d' ' -f1)

case "$mode" in
    capture)
        mkdir "$proof"
        printf '%s\n' "$digest" > "$proof/binary.sha256"
        printf '%s\n' "$target" > "$proof/target"
        for scenario in {0..11}; do
            status=0
            timeout 15 "$@" "$binary" "$scenario" > "$proof/$scenario.stdout" 2> "$proof/$scenario.stderr" || status=$?
            printf '%s\n' "$status" > "$proof/$scenario.status"
        done
        ;;
    verify)
        [[ $# == 0 && -d "$proof" && ! -L "$proof" ]]
        ;;
    *) echo "Expected capture or verify" >&2; exit 2 ;;
esac

expect_bytes() {
    local file=$1 expected=$2
    if [[ ! -f "$file" || -L "$file" ]] || ! printf '%s' "$expected" | cmp -s - "$file"; then
        echo "Unexpected shared semantics result for $target: $file" >&2
        exit 1
    fi
}

expect_case() {
    local scenario=$1 status=$2 value=$3
    local stdout="" stderr=""
    if [[ "$status" == 0 ]]; then
        stdout="$value$newline"
    else
        stderr="$value$newline"
    fi
    expect_bytes "$proof/$scenario.status" "$status"$'\n'
    expect_bytes "$proof/$scenario.stdout" "$stdout"
    expect_bytes "$proof/$scenario.stderr" "$stderr"
}

expect_bytes "$proof/target" "$target"$'\n'
expect_bytes "$proof/binary.sha256" "$digest"$'\n'
expect_case 0 0 4294967297
expect_case 1 0 -1
expect_case 2 0 9
expect_case 3 0 -4294967257
expect_case 4 0 17
expect_case 5 1 reading.rejected
expect_case 6 2 reading.cancelled
expect_case 7 1 'integer addition overflow'
expect_case 8 1 'integer division by zero'
expect_case 9 1 'uint32 addition overflow'
expect_case 10 1 'string contains invalid UTF-8'
expect_case 11 0 -9223372036854775808
sha256sum < "$binary" | cut -d' ' -f1 | cmp - "$proof/binary.sha256"
echo "Verified all 12 shared semantics cases for $target ($digest)."
