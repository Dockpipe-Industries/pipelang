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

# The previous accounting admitted this recursive stack with the file scratch omitted.
cat > "$proof/RecursiveFileRead.pipe" <<'PIPE'
module NativeProof.FileStack;

public Class App {
    private static Result<int,string> Read(int remaining, CancellationToken token) {
        FixedArray<int,500> slots = FixedArray<int,500>.Create(1);
        if (remaining == 0) {
            var bytes = try File.ReadBytes("input", 4, token);
            return Result<int,string>.Success(bytes.Length + slots.At(0));
        }

        int child = try Read(remaining - 1, token);
        return Result<int,string>.Success(child + slots.At(0));
    }

    public static Result<int,string> Run(int remaining, CancellationToken token) {
        return Read(remaining, token);
    }
}
PIPE
status=0
"$sdk/pipelang-objectc" --source "$proof/RecursiveFileRead.pipe" --entry NativeProof.FileStack.App.Run \
    --runtime --llc "$llc" --output "$proof/recursive-file-read.o" \
    > "$proof/recursive-file-read.log" 2>&1 || status=$?
test "$status" -eq 1
test ! -e "$proof/recursive-file-read.o"
grep -F "native recursive call chain exceeds the stack storage limit" "$proof/recursive-file-read.log"

sha256sum "$cli" "$sdk/pipelang-objectc" "$sdk/link-sdk.json" "$proof/consumer/Entry.pipe" \
    > "$proof/inputs.sha256"
