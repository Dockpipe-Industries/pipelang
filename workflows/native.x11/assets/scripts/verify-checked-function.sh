#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
project=$(cd "$(dirname "$0")/../checked-function" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"
generate() {
    "$compiler" --project-root "$project" --source-root src --project-entry Measurement.pipe \
        --entry CheckedFunctionProof.Measurement --cpp-owner "$1" --output "$2"
}
generate "$project/Measurement.json" "$work/Measurement.cpp"
for level in 0 2; do
    "$cxx" -std=c++20 -O"$level" -UNDEBUG -Wall -Wextra -Wpedantic -Werror \
        -frounding-math -fno-fast-math -ffp-contract=off -I"$sdk/include" -I"$project" \
        "$work/Measurement.cpp" "$project/TemporaryMeasurementTest.cpp" -o "$work/measurement-$level"
    env -i "$work/measurement-$level"
done
reject() {
    local filter=$1 expected=$2
    /usr/bin/jq "$filter" "$project/Measurement.json" > "$work/invalid.json"
    if generate "$work/invalid.json" "$work/invalid.cpp" > "$work/rejected.log" 2>&1; then
        printf 'Unexpected checked function contract acceptance for %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$expected" "$work/rejected.log"
    test ! -e "$work/invalid.cpp"
}
reject 'del(.errors.Invalid)' 'checked function errors is missing Invalid'
reject '.errors.Unknown = "unknown"' 'checked function errors contains unexpected field Unknown'
reject '.errors.Invalid = 42' 'checked function diagnostic must be text'
reject 'del(.records["CheckedFunctionProof.Pair"])' 'checked function is missing record CheckedFunctionProof.Pair'
reject 'del(.records["CheckedFunctionProof.Pair"].fields.x)' 'checked function fields is missing x'
reject '.records["CheckedFunctionProof.Pair"].fields.x = "bad()"' 'invalid C++ owner identifier'
reject '.records["CheckedFunctionProof.Pair"].fields.x = "vertical"' 'checked function native fields overlap'
reject '.source = "Impure"' 'checked function requires a synchronous pure bounded-arity method'
reject '.header = "../escape.h"' 'path'
printf 'Checked stateless functions preserve publication, field mapping, diagnostics and caller FP controls\n'

link_sdk=${4:-}
link_digest=${5:-}
llc=${6:-}
if [[ -n "$link_sdk$link_digest$llc" ]]; then
    : "${link_sdk:?Logarithm native proof requires the installed link SDK}"
    : "${link_digest:?Pin the native link manifest}"
    : "${llc:?Select the installed LLVM compiler}"
    for profile in debug release; do
        executable="$work/logarithms-$profile"
        "$sdk/bin/pipelang" build --project-root "$project" --source-root src \
            --project-entry Logarithms.pipe --entry CheckedFunctionProof.Logarithms.Run \
            --target linux-x64 --profile "$profile" --llc "$llc" --linker /usr/bin/ld \
            --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" --output "$executable"
        observed=$(env -i "$executable")
        test "$observed" = 42
    done
    printf 'Binary32/binary64 Log10 native scalar execution passed in debug and release\n'
fi
