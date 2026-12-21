#!/usr/bin/env bash
# Only accept the exact executables selected by the new CMake configuration.
set -euo pipefail

operation=$1
build=$2
archive=$3

# Check the declared inventory before selecting test units.
validate_inventory() {
    local name
    mapfile -t contracts < "$build/json-contracts.txt"
    (( ${#contracts[@]} > 0 ))
    for name in "${contracts[@]}"; do
        [[ "$name" =~ ^json_[[:alnum:]_]+$ ]]
    done
    LC_ALL=C sort -cu "$build/json-contracts.txt"
}

# Compare the selected commands with the expected contract set.
verify_commands() {
    ctest --test-dir "$build" --show-only=json-v1 |
        jq -er --arg root "$build/" '
            [.tests[].command[0] | if startswith($root) then ltrimstr($root) else error("foreign executable") end]
            | unique[]' | cmp - "$build/json-contracts.txt"
}

validate_inventory
case "$operation" in
    seal)
        verify_commands
        tar -C "$build" -czf "$archive" -- "${contracts[@]}"
        sha256sum < "$archive" | cut -d' ' -f1
        ;;
    restore)
        expected=$4
        [[ "$expected" =~ ^[0-9a-f]{64}$ && -f "$archive" && ! -L "$archive" ]]
        [[ $(sha256sum < "$archive" | cut -d' ' -f1) == "$expected" ]]
        tar -tzf "$archive" | cmp - "$build/json-contracts.txt"
        tar -tvzf "$archive" | awk 'substr($0, 1, 1) != "-" { exit 1 }'
        stage=$(mktemp -d "$build/.restore.XXXXXXXX")
        trap 'rm -rf -- "$stage"' EXIT
        tar --no-same-owner --no-same-permissions -xzf "$archive" -C "$stage"
        for name in "${contracts[@]}"; do
            [[ -f "$stage/$name" && -x "$stage/$name" && ! -L "$stage/$name" ]]
            [[ ! -e "$build/$name" && ! -L "$build/$name" ]]
        done
        for name in "${contracts[@]}"; do
            mv "$stage/$name" "$build/$name"
        done
        verify_commands
        ;;
    *) exit 2 ;;
esac
