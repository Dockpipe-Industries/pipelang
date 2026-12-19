#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
project=$(cd "$(dirname "$0")/../scalar-method" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"
generate() {
    "$compiler" --project-root "$project" --source-root src --project-entry Queries.pipe \
        --entry ScalarMethodProof.Queries --cpp-owner "$1" --output "$2"
}
generate "$project/Channel.json" "$work/Channel.cpp"
generate "$project/Meter.json" "$work/Meter.cpp"
generate "$project/Counter.json" "$work/Counter.cpp"
generate "$project/Sample.json" "$work/Sample.cpp"
generate "$project/Accept.json" "$work/Accept.cpp"
generate "$project/Widen.json" "$work/Widen.cpp"
for level in 0 2; do
    "$cxx" -std=c++20 -O"$level" -UNDEBUG -Wall -Wextra -Wpedantic -Werror \
        -frounding-math -fno-fast-math -ffp-contract=off -I"$sdk/include" -I"$project" \
        "$work/Channel.cpp" "$work/Meter.cpp" "$work/Counter.cpp" "$work/Sample.cpp" "$work/Accept.cpp" "$work/Widen.cpp" "$project/TemporaryScalarTest.cpp" -o "$work/scalar-$level"
    env -i "$work/scalar-$level"
    for mode in 1 2 3 4 5; do
        status=0
        (ulimit -c 0; env -i "$work/scalar-$level" "$mode") > "$work/terminated-$level-$mode.log" 2>&1 || status=$?
        if [[ "$status" != 86 ]]; then
            printf 'Scalar invariant breach did not terminate for mode%s (status%s)\n' "$mode" "$status" >&2
            exit 1
        fi
    done
done
reject() {
    local descriptor=$1 filter=$2 expected=$3
    /usr/bin/jq "$filter" "$project/$descriptor.json" > "$work/invalid.json"
    if generate "$work/invalid.json" "$work/invalid.cpp" > "$work/rejected.log" 2>&1; then
        printf 'Unexpected scalar method acceptance for %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$expected" "$work/rejected.log"
    test ! -e "$work/invalid.cpp"
}
reject Meter '.source = "Impure"' 'scalar method requires a synchronous pure bounded-arity method'
reject Meter '.context[0].parameter = "missing"' 'scalar method context parameter was not found'
reject Meter '.context += [.context[0]]' 'scalar method context parameter is duplicated'
reject Meter '.context[0].member = "bad()"' 'invalid C++ owner identifier'
reject Meter '.const = "yes"' 'scalar method const must be Boolean'
reject Widen '.source = "Overflow"' 'scalar method requires a checked caller-host numeric export'
reject Meter '.falseDiagnostic = "failure"' 'diagnostic requires a plain Boolean method'
reject Accept '.noexcept = true' 'diagnostic cannot write a string in a noexcept method'
reject Sample '.byValue = []' 'scalar method byValue requires a bounded parameter list'
reject Sample '.byValue = ["missing"]' 'scalar method byValue requires a public record parameter'
reject Sample '.byValue = ["calibration"]' 'scalar method byValue requires a public record parameter'
reject Sample '.byValue = ["offset"]' 'scalar method byValue requires a public record parameter'
reject Sample '.byValue += ["point"]' 'scalar method byValue parameter is duplicated'
reject Channel '.context[0].member = "a.b()"' 'invalid C++ owner identifier'
reject Channel '.context[0].enumType = "bad;"' 'invalid C++ owner identifier'
reject Channel '.context[0].integerType = "int"' 'enum context requires Source int'
reject Channel '.returnOptionalEnum.members = []' 'optional enum requires one to 256 members'
reject Channel '.returnOptionalEnum.members = ["Quiet", "Quiet"]' 'duplicate optional enum member'
reject Channel '.returnOptionalEnum.members[0] = "Quiet()"' 'invalid C++ owner identifier'
reject Channel 'del(.onFailure)' 'scalar method requires explicit failure policy'
reject Counter 'del(.onFailure)' 'scalar method requires explicit failure policy'
reject Counter '.onFailure = "throw"' 'unsupported scalar method failure policy'
reject Counter '.returnIntegerType = "std::uint64_t"' 'unsupported scalar method integerType'
reject Counter '.noexcept = "yes"' 'scalar method noexcept must be Boolean'
printf 'Const scalar methods preserve context, zero allocations, exact unsigned bounds and fail-closed noexcept publication\n'
