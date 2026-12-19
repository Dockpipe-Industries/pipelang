#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
work=$3
project=$(cd "$(dirname "$0")/../owner" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"
generate() {
    "$compiler" --project-root "$project" --project-entry Gauge.pipe --entry Meter.Gauge \
        --cpp-owner "$1" --output "$2"
}

generate "$project/Gauge.json" "$work/Gauge.cpp"
for level in 0 2; do
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -O"$level" \
        -I"$sdk/include" -I"$project" "$work/Gauge.cpp" "$project/TemporaryGaugeTest.cpp" \
        -o "$work/gauge-$level"
    env -i "$work/gauge-$level"
done

reject() {
    local filter=$1 expected=$2
    /usr/bin/jq "$filter" "$project/Gauge.json" > "$work/invalid.json"
    if generate "$work/invalid.json" "$work/invalid.cpp" > "$work/rejected.log" 2>&1; then
        printf 'Unexpected owner contract acceptance for %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$expected" "$work/rejected.log"
    test ! -e "$work/invalid.cpp"
}
reject '.methods[0].const = true' 'const owner method mutates state'
reject '.methods[0].parameters = []' 'owner method arity mismatch'
reject '.record.members.active = "revision"' 'overlapping owner record fields'
reject '.methods[1].name = "read()"' 'invalid C++ owner identifier'
reject '.thread.field = "reading"' 'owner thread and record storage overlap'
reject '.protocol = "pipelang.cpp-owner.v2"' 'invalid C++ owner protocol or unit'
reject '.methods[0].source = "Missing"' 'expected a unique owner method Missing'
reject '.record.members.active = "active.low"' 'invalid packed member'
reject '.methods[0].statusOnly = true' 'status-only owner method requires a supported result payload'
reject '.methods[1].statusOnly = true' 'status-only owner method requires a supported result payload'
reject '.methods[3].statusOnly = 1' 'owner statusOnly must be Boolean'
reject '.methods[3].optional = "Mode"' 'status-only owner method cannot map an optional payload'
reject '.methods = []' 'invalid owner method count'
printf 'Fixed owner declarations, publication and thread affinity passed\n'
