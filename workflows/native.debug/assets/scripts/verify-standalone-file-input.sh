#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

build=$1
sdk=$2
llc=$3
proof=$4
cli=$5
assets=$(cd "$(dirname "$0")/.." && pwd -P)
runtime="$PWD/sdk/pipeview/model/native"
cxx=$(<"$build/native-app-runtime-compiler")
link_digest=$(<"$sdk/link-sdk.sha256")

mkdir -p "$proof/consumer"
cp "$assets/StandaloneFileInput.pipe" "$proof/consumer/Entry.pipe"
printf pipe > "$proof/first"
printf sdk > "$proof/second"
: > "$proof/empty"
mkfifo "$proof/fifo"

"$cli" build --target linux-x64 --profile release \
    --entry NativeProof.StandaloneFileInput.App.Run --source "$proof/consumer/Entry.pipe" \
    --llc "$llc" --linker /usr/bin/ld \
    --link-sdk "$sdk" --link-sdk-sha256 "$link_digest" --output "$proof/file-input"
test "$("$proof/file-input" "$proof/first" "$proof/second" repeat)" = 7

reject_input() {
    local path=$1 mode=$2 diagnostic=$3 status=0
    "$proof/file-input" "$path" "$proof/second" "$mode" > "$proof/$mode.stdout" \
        2> "$proof/$mode.stderr" || status=$?
    test "$status" -eq 1
    test ! -s "$proof/$mode.stdout"
    test "$(cat "$proof/$mode.stderr")" = "$diagnostic"
}
reject_input "$proof/first" oversized file.input_limit
reject_input "$proof/fifo" nonregular file.not_regular

"$cxx" -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread \
    -I "$runtime/include" -I "$runtime/src" "$assets/StandaloneFileInputRuntime.cpp" \
    "$runtime/src/NativeFileInput.cpp" -o "$proof/ownership"
"$proof/ownership" "$proof/empty" "$proof/first" "$proof/missing"

sha256sum "$cli" "$sdk/pipelang-objectc" "$sdk/link-sdk.json" "$proof/consumer/Entry.pipe" \
    > "$proof/inputs.sha256"
