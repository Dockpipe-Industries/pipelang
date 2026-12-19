#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
project=$(cd "$(dirname "$0")/../inline-scalar" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"
generate() {
    "$compiler" --project-root "$project" --source-root src --project-entry Membership.pipe \
        --entry InlineScalarProof.Membership --cpp-owner "$1" --output "$2"
}
generate "$project/Membership.json" "$work/Membership.hpp"
generate "$project/Present.json" "$work/Present.hpp"
for level in 0 2; do
    "$cxx" -std=c++20 -O"$level" -Wall -Wextra -Werror -Wpedantic -UNDEBUG \
        -I"$project" -I"$work" "$project/TemporaryMembershipTest.cpp" \
        "$project/TemporaryMembershipSecond.cpp" -o "$work/inline-$level"
    env -i "$work/inline-$level"
done

reject() {
    local filter=$1 expected=$2
    jq "$filter" "$project/Membership.json" > "$work/refused.json"
    if generate "$work/refused.json" "$work/refused.hpp" > "$work/diagnostic" 2>&1; then
        echo "Unexpected inline scalar acceptance for $filter" >&2
        exit 1
    fi
    grep -F "$expected" "$work/diagnostic"
    test ! -e "$work/refused.hpp"
}
reject '.context[0].unsignedWord = "signed"' 'unsupported unsigned context word'
reject '.context[0].integerType = "int"' 'unsigned word context requires Source uint32'
reject '.enumParameters.extra = "Other"' 'unknown scalar enum parameter'
reject '.enumParameters.low = "Other"' 'enum parameter requires a public Source int'
reject '.enumParameters.index = "Other()"' 'invalid C++ owner identifier'
printf 'Header-only scalar methods passed enum, word, macro, multi-unit and boundary controls.\n'
