#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${PIPELANG_X87_PROOF:?Select a fresh absolute proof directory}"
: "${PIPELANG_NATIVE_RUNNER:?Select the qualified containment runner}"
: "${PIPELANG_NATIVE_RUNNER_SHA256:?Pin the qualified runner}"
proof=$PIPELANG_X87_PROOF
build=${PIPELANG_X87_BUILD:-$proof/build}
[[ "$build" == /* && "$build/" != "$PWD/"* ]]
mode=${PIPELANG_X87_MODE:-source}
sdk=${PIPELANG_X87_SDK:-}
sdk_sha256=${PIPELANG_X87_SDK_SHA256:-}
llc=${PIPELANG_X87_LLC:-}
case "$mode" in
    source) ;;
    installed)
        : "${sdk:?Select the installed SDK}"
        : "${sdk_sha256:?Pin the installed SDK manifest}"
        : "${llc:?Select the LLVM compiler}"
        [[ "$sdk" == /* && "$llc" == /* && -x "$llc" ]]
        ;;
    *) printf 'Unknown x87 qualification mode %s\n' "$mode" >&2; exit 64 ;;
esac
runner=$PIPELANG_NATIVE_RUNNER
script=$(realpath "$0")
assets=$(dirname "$(dirname "$script")")
case "$(uname -m)" in
    x86_64) ;;
    *) printf 'x87 observation fixture requires an x86_64 host\n' >&2; exit 77 ;;
esac
printf '%s  %s\n' "$PIPELANG_NATIVE_RUNNER_SHA256" "$runner" | sha256sum --check --status
if [[ ${1:-} != --inside ]]; then
    [[ "$proof" == /* && "$proof/" != "$PWD/"* ]]
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 900 -- \
        /usr/bin/env PIPELANG_X87_PROOF="$proof" PIPELANG_X87_BUILD="$build" PIPELANG_NATIVE_RUNNER="$runner" \
        PIPELANG_NATIVE_RUNNER_SHA256="$PIPELANG_NATIVE_RUNNER_SHA256" \
        PIPELANG_X87_MODE="$mode" PIPELANG_X87_SDK="$sdk" \
        PIPELANG_X87_SDK_SHA256="$sdk_sha256" PIPELANG_X87_LLC="$llc" \
        /bin/bash "$script" --inside
fi
: "${CONTAINED_JOB_SLICE:?Observation requires aggregate containment}"
unit() {
    local name=$1
    shift
    "$runner" unit --output "$proof/$name" --estate "$proof" --timeout 600 -- "$@" \
        > "$proof/$name.launcher.log" 2>&1 || {
        tail -30 "$proof/$name.output"
        return 1
    }
}
if [[ "$mode" == installed ]]; then
    unit installed-sdk "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" \
        --manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sha256 "$sdk_sha256"
    unit observation /bin/bash "$assets/scripts/verify-installed.sh" "$sdk" "$llc" "$proof/results"
else
    unit configure /usr/bin/cmake -S sdk/pipeview/model -B "$build" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=/usr/bin/c++ \
        -DPIPELANG_BUILD_NATIVE_OBJECT_PROOF=OFF
    unit compiler /usr/bin/cmake --build "$build" --parallel 1 --target pipelang-modelc
    unit observation /bin/bash "$assets/scripts/verify.sh" "$build/model-compiler/pipelang-modelc" "$proof/results"
fi
cat "$proof/observation.output"
