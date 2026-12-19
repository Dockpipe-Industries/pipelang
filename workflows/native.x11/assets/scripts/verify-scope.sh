#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
work=$3
llc=$4
project=$(cd "$(dirname "$0")/../scope" && pwd -P)
native="$sdk/share/pipelang-model/native-application"
compiler="$native/pipelang-objectc"
mkdir -p "$work"
common=(--project-root "$project" --project-entry Scope.pipe)
project_scope() {
    "$compiler" "${common[@]}" --entry Meter.Scope.Scope --cpp-owner "$1" --output "$2"
}
project_scope "$project/Scope.json" "$work/Scope.cpp"
for profile in debug release; do
    flags=(-O0 -g)
    if [[ $profile == release ]]; then
        flags=(-O2)
    fi
    "$compiler" "${common[@]}" --entry Meter.Scope.Scope.Claim --host-symbol proof_scope \
        --host-method Second --host-method Finish --host-method Dispose --target linux-x64 --llc "$llc" \
        --profile "$profile" --output "$work/receiver-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread "${flags[@]}" \
        -I"$sdk/include" -I"$project" "$work/Scope.cpp" "$project/TemporaryScopeTest.cpp" \
        "$work/receiver-$profile.o" "$native/libpipelang_native_app_runtime.a" -ldl -o "$work/run-$profile"
    env -i /usr/bin/timeout 10 "$work/run-$profile"
    printf 'Generated scope factories and lifetime passed in %s\n' "$profile"
done

reject_scope() {
    local filter=$1 diagnostic=$2
    /usr/bin/jq "$filter" "$project/Scope.json" > "$work/rejected.json"
    if project_scope "$work/rejected.json" "$work/rejected.cpp" > "$work/rejected.log" 2>&1; then
        printf 'Invalid scope contract accepted: %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$work/rejected.log"
    test ! -e "$work/rejected.cpp"
}

reject_scope '.scopes = []' 'invalid scope count'
reject_scope '.dispose = .finish' 'scope finish and disposal must be distinct'
reject_scope '.scopes[1].acquire = .scopes[0].acquire' 'duplicate scope class or operation'
reject_scope '.scopes[0].acquire = "Missing"' 'expected one service operation Missing'
reject_scope '.scopes[0].factory = "create()"' 'invalid C++ owner identifier'
