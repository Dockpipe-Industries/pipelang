#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

if [[ ${1:-} == --reject-invalidated ]]; then
    proof=$2
    shift 2
    if "$@" > "$proof/diagnostic.txt" 2>&1; then
        echo "Accepted an unchecked nullable field after mutation" >&2
        exit 1
    fi
    cat "$proof/diagnostic.txt"
    grep -Fq 'expected int, got int?' "$proof/diagnostic.txt"
    test ! -e "$proof/invalid"
    exit 0
fi

if [[ $# == 0 ]]; then
    toolchain=${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select a qualified build}
    proof=${PIPELANG_MATCH_PROOF:?Select a fresh proof directory}
    [[ "$proof" == /* && "$proof" == "$(realpath -m "$proof")" && "$proof/" != "$PWD/"* ]]
    mkdir "$proof"
    if ! "$toolchain/sdk/bin/pipelang-contained" job --output "$proof/job" --estate "$proof" --timeout 300 -- \
        /bin/bash "$0" "${PIPELANG_NATIVE_BUILD_DIRECTORY:-$toolchain/build}" "$proof" "${PIPELANG_MATCH_LLC:?Select LLVM llc}" \
        "${PIPELANG_MATCH_SDK_SHA256:?Pin the installed manifest}" "$toolchain/sdk" > "$proof/launcher.log" 2>&1; then
        tail -c 4000 "$proof/job.output" "$proof/launcher.log"
        exit 1
    fi
    cat "$proof/job.output"
    exit 0
fi

: "${CONTAINED_JOB_SLICE:?Verified job required}"
build=$1
proof=$2
llc=$3
pin=$4
sdk=$5
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
runtime="$sdk/share/pipelang-model/native-application"
compiler="$runtime/pipelang-objectc"
tool="$sdk/bin/pipelang-sdk-tool"

unit() {
    local name=$1
    shift
    if ! "$sdk/bin/pipelang-contained" unit --output "$proof/$name" --estate "$proof" --timeout 60 -- \
        "$@" > "$proof/$name.log" 2>&1; then
        tail -c 3000 "$proof/$name.output" "$proof/$name.log"
        exit 1
    fi
    echo "$name passed"
}

unit verify "$tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$pin"
sha256sum "$compiler" "$manifest" | tee "$proof/checksums"
unit stage /bin/bash workflows/native.debug/assets/scripts/stage-runtime-sdk.sh \
    "$compiler" "$runtime/libpipelang_native_app_runtime.a" "$proof/link" \
    "$build/native-app-runtime-compiler" "$tool"
native_options=(
    --executable --target linux-x64 --entry MatchProof.Entry.Run
    --llc "$llc" --linker /usr/bin/ld
    --link-sdk "$proof/link" --link-sdk-sha256 "$(<"$proof/link/link-sdk.sha256")"
)
for profile in debug release; do
    unit "compile-$profile" "$compiler" "${native_options[@]}" --profile "$profile" \
        --project-root "$PWD/workflows/test/assets/nullable-match" --project-entry Entry.pipe \
        --output "$proof/app-$profile"
    unit "run-$profile" /usr/bin/env -i "$proof/app-$profile"
    test "$(<"$proof/run-$profile.output")" = 42
done

unit reject-invalidated /bin/bash "$0" --reject-invalidated "$proof" "$compiler" \
    --source "$PWD/workflows/test/assets/nullable-match/Invalidated.pipe" "${native_options[@]}" \
    --profile debug \
    --output "$proof/invalid"
