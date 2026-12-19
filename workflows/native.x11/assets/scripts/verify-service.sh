#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
work=$3
llc=$4
project=$(cd "$(dirname "$0")/../service" && pwd -P)
native="$sdk/share/pipelang-model/native-application"
compiler="$native/pipelang-objectc"
mkdir -p "$work"
common=(--project-root "$project" --project-entry Session.pipe)
project_service() {
    "$compiler" "${common[@]}" --entry Meter.Session --cpp-owner "$1" --output "$2"
}

project_service "$project/Session.json" "$work/Session.cpp"
for profile in debug release; do
    flags=(-O0 -g)
    if [[ $profile == release ]]; then
        flags=(-O2)
    fi
    "$compiler" "${common[@]}" --entry Meter.Session.Initialize --host-symbol proof_session \
        --host-method Read --host-method Shutdown --target linux-x64 --llc "$llc" \
        --profile "$profile" --output "$work/receiver-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread "${flags[@]}" \
        -I"$sdk/include" -I"$project" "$work/Session.cpp" "$project/TemporarySessionTest.cpp" \
        "$work/receiver-$profile.o" "$native/libpipelang_native_app_runtime.a" -ldl -o "$work/run-$profile"
    env -i /usr/bin/timeout 10 "$work/run-$profile"
    printf 'Injected service and typed result projection passed in %s\n' "$profile"
done

reject() {
    local filter=$1 diagnostic=$2
    /usr/bin/jq "$filter" "$project/Session.json" > "$work/bad.json"
    if project_service "$work/bad.json" "$work/bad.cpp" > "$work/reject.log" 2>&1; then
        printf 'Invalid service projection accepted: %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$work/reject.log"
    test ! -e "$work/bad.cpp"
}
reject '.methods[0].callback = []' 'service callback arity mismatch'
reject '.methods[1].callback[0] = "token"' 'expected callback cancellation token'
reject 'del(.records[1].fields.label)' 'incomplete service record'
reject 'del(.records[0])' 'nested service record requires an earlier mapping'
reject '.records[1].fields.samples.factory = "make"' 'list fields require direct element mappings'
reject '.dispose = "read"' 'service disposal requires a parameterless no-result callback'
reject '.symbol = "bad()"' 'invalid C++ owner identifier'
reject '.interface = "Meter.Session"' 'injected host interface'

/bin/bash "$(dirname "$0")/verify-stream.sh" "$sdk" "$cxx" "$work/stream" "$llc"

/bin/bash "$(dirname "$0")/verify-scope.sh" "$sdk" "$cxx" "$work/scope" "$llc"

/bin/bash "$(dirname "$0")/verify-history.sh" "$sdk" "$cxx" "$work/history" "$llc"
/bin/bash "$(dirname "$0")/verify-snapshot.sh" "$sdk" "$cxx" "$work/snapshot" "$llc"

/bin/bash "$(dirname "$0")/verify-byte-graph.sh" "$sdk" "$cxx" "$work/byte-graph" "$llc"

/bin/bash "$(dirname "$0")/verify-json-owner.sh" "$sdk" "$cxx" "$work/json-owner" "$llc"
