#!/usr/bin/env bash
# Exercise both shard layouts without compiling synthetic fixtures.
set -euo pipefail
scripts=workflows/test/assets/scripts
proof=$(mktemp -d)
trap 'rm -rf -- "$proof"' EXIT
inventory="$scripts/portable-fixtures.txt"
receipt="$proof/executed-fixtures.txt"

verify() {
    cmake "-DSHARD=$1" "-DPROOF=$proof" -P "$scripts/verify-portable-fixtures.cmake"
}

expect_failure() {
    if verify "$1" > "$proof/negative.log" 2>&1; then
        echo "Invalid fixture receipt accepted for $1" >&2
        exit 1
    fi
    grep -Fq "$2" "$proof/negative.log"
}

for shard in language extended projects compiler-models compiler-flow compiler-async libraries-core libraries-json; do
    awk -v shard="$shard" '$1 == shard {print $2}' "$inventory" > "$receipt"
    verify "$shard"
done
awk '$1 ~ /^compiler-/ {print $2}' "$inventory" > "$receipt"
verify compiler
awk '$1 ~ /^libraries-/ {print $2}' "$inventory" > "$receipt"
verify libraries-runtime
cut -d' ' -f2 "$inventory" > "$receipt"
verify all
expect_failure unknown 'unknown portable fixture shard'
echo semantics >> "$receipt"
expect_failure all 'duplicate fixture'
awk '$2 != "semantics" {print $2}' "$inventory" > "$receipt"
expect_failure all 'missed required fixtures: semantics'
