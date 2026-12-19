#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
work=$3
llc=$4
project=$(cd "$(dirname "$0")/../snapshot" && pwd -P)
native="$sdk/share/pipelang-model/native-application"
mkdir -p "$work"
compiler=("$native/pipelang-objectc" --project-root "$project" --project-entry Station.pipe)
/usr/bin/jq 'del(.publication) | .namespace = "limited" | .evaluationSteps = 32' "$project/Station.json" > "$work/limited.json"
"${compiler[@]}" --entry Weather.Station --cpp-owner "$work/limited.json" --output "$work/Limited.hpp"
for profile in debug release; do
    flags=(-O0 -g)
    if [[ $profile == release ]]; then
        flags=(-O2)
    fi
    "${compiler[@]}" --entry Weather.Station.Read --host-symbol station --host-method Clear \
        --host-method Fault --host-method Cancel --host-method Calibrate --host-method IsChannel --host-method Delta --host-method Connect --target linux-x64 --llc "$llc" \
        --profile "$profile" --output "$work/receiver-$profile.o"
    "${compiler[@]}" --entry Weather.Station --cpp-owner "$project/Station.json" --output "$work/Snapshot.hpp"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread "${flags[@]}" \
        -I"$sdk/include" -I"$work" -I"$project" "$project/TemporarySnapshot.cpp" "$work/receiver-$profile.o" \
        "$native/libpipelang_native_app_runtime.a" -ldl -o "$work/run-$profile"
    env -i /usr/bin/timeout 15 "$work/run-$profile"
done

reject() {
    local filter=$1 extension=$2 expected=$3
    /usr/bin/jq "$filter" "$project/Station.json" > "$work/refused.json"
    if "${compiler[@]}" --entry Weather.Station --cpp-owner "$work/refused.json" \
        --output "$work/refused.$extension" > "$work/refused.log" 2>&1; then
        printf 'Unexpected snapshot acceptance for %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$expected" "$work/refused.log"
    test ! -e "$work/refused.$extension"
}
reject '.method = "Unknown"' hpp 'expected one service operation Unknown'
reject '.namespace = "bad;name"' hpp 'invalid C++ owner identifier'
reject '.' cpp 'snapshot readers require .hpp output'
reject '.method = "Transport"' hpp 'ordinary hosted snapshots require a typed error'
reject '.methods += ["Read"]' hpp 'duplicate snapshot method'
reject '.methods += ["Unknown"]' hpp 'expected one service operation Unknown'
reject '.methods = "Clear"' hpp 'invalid snapshot method count'
/usr/bin/jq 'del(.methods, .publication)' "$project/Station.json" > "$work/reader.json"
"${compiler[@]}" --entry Weather.Station --cpp-owner "$work/reader.json" --output "$work/Reader.hpp"
grep -F 'inline Snapshot read(' "$work/Reader.hpp"
if grep -F 'class Session final' "$work/Reader.hpp"; then
    exit 1
fi

for invalid in 0 -1 4194305 1.5 true '"128"'; do
    reject ".evaluationSteps = $invalid" hpp 'snapshot evaluationSteps must be an integer'
done
reject 'del(.methods) | .evaluationSteps = 128' hpp 'snapshot evaluationSteps requires a session'
reject '.publication.methods += ["Read"]' hpp 'unique exported publication method'
reject '.publication.owners[0].thread = "current"' hpp 'snapshot publication storage overlaps'
reject '.publication.owners[0].record = "absent"' hpp 'unknown snapshot publication field'
reject '.publication.owners[0].arrays[0].index = "label"' hpp 'requires integer indices'
reject '.publication.owners[0].arrays[0].rows = "measurement"' hpp 'publication array requires a list'
reject '.publication.owners[0].members.low = "mask"' hpp 'packed snapshot storage requires two'
reject '.publication.owners[0].members.channel = "ready"' hpp 'duplicate snapshot publication member'
reject '.publication.owners[0].members.ready = "ready()"' hpp 'invalid C++ owner identifier'
reject '.publication.delivery.Delta.field = "detail"' hpp 'optional publisher payload'
reject '.publication.delivery.Delta.publisher = "Fault"' hpp 'requires exported publication methods'
reject '.publication.collections.Read.limit = 4097' hpp 'collection limit must be an integer'
reject '.publication.collections.Read.limit = 0.5' hpp 'collection limit must be an integer'
reject '.publication.collections.Read.rows = "measurement"' hpp 'collection requires a list'
reject '.publication.collections.Read.arguments[0].members.index = "run()"' hpp 'invalid C++ owner identifier'
reject '.publication.collections.Read.arguments[0].members.index = "quality.flag"' hpp 'overlapping collection members'
reject '.publication.collections.Read.arguments[0].bits = ["quality"]' hpp 'bit preservation requires an int'
reject '.publication.collections.Read.arguments[1] = "absent"' hpp 'unknown snapshot collection field'
reject '.publication.collections.Fault = .publication.collections.Read' hpp 'collection requires a selected'
reject '.publication.delivery.Delta.field = "progress..applied"' hpp 'C++ identifier must be bounded nonempty text'
reject '.publication.delivery.Delta.result.code = "detail"' hpp 'message and optional error code'
reject '.publication.delivery.Delta.result.invalid = "Absent"' hpp 'declared admission and conversion error codes'
reject '.publication.delivery.Delta.result.type = "bad()"' hpp 'invalid C++ owner identifier'
reject 'del(.publication.collections.Delta)' hpp 'requires a collection for the same method'
reject 'del(.publication.delivery.Connect)' hpp 'void publication requires a delivery binding'
reject '.publication.delivery.Connect.publisher = "Connect"' hpp 'delivery publisher must publish a record'
