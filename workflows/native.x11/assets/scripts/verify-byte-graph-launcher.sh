#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
link_sdk=$4
link_digest=$5
llc=$6
assets=$(cd "$(dirname "$0")/../byte-graph" && pwd -P)
mkdir -p "$work/src"
cp "$assets/src/ByteGraph.pipe" "$assets/src/ByteChunk.pipe" "$work/src/"
verify_launcher() {
    local executable=$1 proof=$2 status=0 invalidIndex=0
    mkdir -p "$proof"
    env -i "$executable" 33 --evaluation-steps-per-segment=1048576 > "$proof/default.stdout" 2> "$proof/default.stderr" || status=$?
    test "$status" -eq 1
    test ! -s "$proof/default.stdout"
    grep -F 'storage limit' "$proof/default.stderr"
    for capacity in 134217728 536870912; do
        observed=$(env -i "$executable" 33 --byte-graph-bytes="$capacity" --evaluation-steps-per-segment=1048576)
        test "$observed" = 34603008
    done
    observed=$(env -i "$executable" 192 --byte-graph-bytes=536870912 --evaluation-steps-per-segment=33554432)
    test "$observed" = 201326592
    for invalid in '' 0 -1 536870913 18446744073709551616 junk; do
        status=0
        env -i "$executable" 1 --byte-graph-bytes="$invalid" > "$proof/invalid-$invalidIndex.stdout" 2> "$proof/invalid-$invalidIndex.stderr" || status=$?
        test "$status" -eq 64
        test ! -s "$proof/invalid-$invalidIndex.stdout"
        grep -Fx 'expected between 1 and 536870912 byte graph bytes' "$proof/invalid-$invalidIndex.stderr"
        invalidIndex=$((invalidIndex + 1))
    done
    status=0
    env -i "$executable" 1 --byte-graph-bytes=134217728 --byte-graph-bytes=134217728 > "$proof/duplicate.stdout" 2> "$proof/duplicate.stderr" || status=$?
    test "$status" -eq 64
    grep -Fx 'expected between 1 and 536870912 byte graph bytes' "$proof/duplicate.stderr"
}
for profile in debug release; do
    build=("$sdk/bin/pipelang" build --project-root "$work" --source-root src --project-entry ByteGraph.pipe
        --entry ByteGraphProof.ByteGraph.Run --target linux-x64 --profile "$profile" --llc "$llc" --linker /usr/bin/ld)
    "${build[@]}" --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" --output "$work/static-$profile"
    verify_launcher "$work/static-$profile" "$work/static-$profile-proof"
    if [[ -f "$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.so.19" ]]; then
        shared="$work/shared-$profile"
        /bin/bash "$(dirname "$0")/../../../native.debug/assets/scripts/stage-linux-shared-sdk.sh" "$sdk" "$cxx" "$shared"
        mkdir "$work/shared-app-$profile"
        "${build[@]}" --linux-shared-runtime --link-sdk "$shared" --link-sdk-sha256 "$(<"$shared/link-sdk.sha256")" --output "$work/shared-app-$profile/run"
        verify_launcher "$work/shared-app-$profile/run" "$work/shared-$profile-proof"
    fi
    printf 'Byte graph launcher selection passed in %s\n' "$profile"
done
