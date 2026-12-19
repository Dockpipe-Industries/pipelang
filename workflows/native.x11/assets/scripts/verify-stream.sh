#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=${1:?}
cxx=${2:?}
work=${3:?}
llc=${4:?}
project=$(cd "$(dirname "$0")/../stream" && pwd -P)
native="$sdk/share/pipelang-model/native-application"
compiler="$native/pipelang-objectc"
mkdir -p "$work"
common=(--project-root "$project" --project-entry Stream.pipe)
"$compiler" "${common[@]}" --entry StreamProof.Stream --cpp-owner "$project/Stream.json" --output "$work/Stream.cpp"
for profile in debug release; do
    flags=(-O0 -g)
    if [[ "$profile" == release ]]; then
        flags=(-O2)
    fi
    "$compiler" "${common[@]}" --entry StreamProof.Stream.Start --host-symbol proof_stream \
        --host-method Enable --host-method Write --host-method Close \
        --host-method Borrow --host-method Stale --host-method Altered --target linux-x64 --llc "$llc" \
        --profile "$profile" --output "$work/receiver-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread "${flags[@]}" \
        -I"$sdk/include" -I"$project" "$work/Stream.cpp" "$project/TemporaryStreamTest.cpp" \
        "$work/receiver-$profile.o" "$native/libpipelang_native_app_runtime.a" -ldl -o "$work/run-$profile"
    env -i /usr/bin/timeout 10 "$work/run-$profile"
    printf 'Generic record factories, members, callback renaming and float spans passed (%s).\n' "$profile"
done

reject_stream_contract() {
    local filter=$1 diagnostic=$2
    local candidate="$work/refused.cpp"
    /usr/bin/jq "$filter" "$project/Stream.json" > "$work/refused.json"
    if "$compiler" "${common[@]}" --entry StreamProof.Stream --cpp-owner "$work/refused.json" \
        --output "$candidate" > "$work/refused.log" 2>&1; then
        printf 'Invalid stream projection accepted: %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$work/refused.log"
    test ! -e "$candidate"
}

reject_stream_contract '.getter = "value"' 'service config and getter must be supplied together'
reject_stream_contract '.records[0].fields.rate.member = "rate"' 'expected a getter or a data member'
reject_stream_contract '.methods[0].argument = {"type":"float","borrowed":true}' \
    'borrowed input requires an integer ticket and length record'
reject_stream_contract '(.methods[] | select(.source == "Borrow")).argument.byReference = true' \
    'borrowed input requires an unmodified float span'
reject_stream_contract '.methods[1].resultType = "unsigned"' 'resultType requires an integer result'
