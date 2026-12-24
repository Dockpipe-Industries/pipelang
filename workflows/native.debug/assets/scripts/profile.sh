#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
proof=${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?select a verified installed toolchain}
work=${PIPELANG_PROFILE_PROOF:?select a fresh proof directory}
[[ $work == /* && $proof == /* ]]
mkdir -m 700 "$work"
runner="$proof/build/containedexec/pipelang-contained"
runtime="$proof/sdk/share/pipelang-model/native-application"
assets="$PWD/workflows/native.debug/assets"
llc=$(command -v llc)
profiler=$(command -v valgrind)
environment=(/usr/bin/env)
if [[ -n ${VALGRIND_LIB:-} ]]; then
    environment+=("VALGRIND_LIB=$VALGRIND_LIB")
fi

measure() {
    local phase=$1
    shift
    if ! "$runner" job --output "$work/$phase" --estate "$work" --timeout 90 -- "$@" >"$work/$phase.log" 2>&1; then
        tail -c 3000 "$work/$phase.log" >&2
        if [[ -f "$work/$phase.output" ]]; then
            tail -c 3000 "$work/$phase.output" >&2
        fi
        exit 1
    fi
}

cp -R "$assets/profile" "$work/consumer"
measure compile "$runtime/pipelang-objectc" --runtime --profile debug --target host --llc "$llc" \
    --entry NativeProfile.Entry.Run --project-root "$work/consumer" --project-entry Entry.pipe --output "$work/probe.o"
measure link /usr/bin/c++ -no-pie "$work/probe.o" "$runtime/libpipelang_native_app_runtime.a" -pthread -o "$work/probe"
cd "$work"
sha256sum probe probe.o consumer/src/*.pipe "$runtime/pipelang-objectc" \
    "$proof/sdk/share/pipelang-model/sdk-manifest.json" > identity.sha256
uname -sm > target.txt
"$profiler" --version >> target.txt
measure baseline "$work/probe"
measure cpu "${environment[@]}" "$profiler" --tool=callgrind --compress-strings=no --compress-pos=no \
    "--callgrind-out-file=$work/cpu.out" "$work/probe"
measure heap "${environment[@]}" "$profiler" --tool=dhat "--dhat-out-file=$work/heap.dhat" "$work/probe"
sha256sum --check identity.sha256
bash "$assets/scripts/check-profile.sh"
