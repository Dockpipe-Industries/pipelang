#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
llc=$4
assets=$(cd "$(dirname "$0")/../callback-projection" && pwd -P)
native="$sdk/share/pipelang-model/native-application"
compiler="$native/pipelang-objectc"
common=(--project-root "$assets" --source-root src --project-entry Owner.pipe)
"$compiler" "${common[@]}" --entry CallbackProjectionProof.Owner \
    --cpp-owner "$assets/Owner.json" --output "$work/Owner.cpp"

for profile in debug release; do
    flags=(-O0 -g)
    if [[ "$profile" == release ]]; then
        flags=(-O2)
    fi
    "$compiler" "${common[@]}" --entry CallbackProjectionProof.Owner.Ping \
        --host-symbol callback_projection_owner --host-method Retain --host-method Invoke \
        --host-method Errors --host-method EchoCallback --host-method EchoError \
        --host-method EchoErrors --host-method EchoErrorArray --host-method EchoCallbacks \
        --host-method EchoEnvelope --host-method Clear \
        --target linux-x64 --profile "$profile" --llc "$llc" --output "$work/owner-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread "${flags[@]}" \
        -I"$sdk/include" -I"$assets" "$work/Owner.cpp" "$assets/TemporaryProjectedWorkTest.cpp" \
        "$work/owner-$profile.o" "$native/libpipelang_native_app_runtime.a" \
        -ldl -o "$work/projection-$profile"
    timeout 20 "$work/projection-$profile"
    printf 'Owned compatibility projections passed (%s).\n' "$profile"
done

reject() {
    local filter=$1 diagnostic=$2
    jq "$filter" "$assets/Owner.json" > "$work/invalid.json"
    if "$compiler" "${common[@]}" --entry CallbackProjectionProof.Owner \
        --cpp-owner "$work/invalid.json" --output "$work/invalid.cpp" > "$work/refusal.log" 2>&1; then
        printf 'Invalid callback projection was accepted: %s\n' "$filter" >&2
        exit 1
    fi
    rg -Fq "$diagnostic" "$work/refusal.log"
    test ! -e "$work/invalid.cpp"
}
reject 'del(.callbackProjection, .callbackProjectionError)' 'owned callbacks require explicit nativeStopToken projection'
reject 'del(.callbackProjectionError)' 'owned callback projection requires its explicit error code'
reject '.callbackProjectionError = "Missing"' 'owned callback projection error must name a declared failure code'
reject '.callbackProjection = "poll"' 'unknown owned callback projection'
reject '.methods[1].argument.type = "bad"' 'owned service argument must match its native projection'
