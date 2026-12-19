#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
work=$3
project=$(cd "$(dirname "$0")/../factory" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"

generate() {
    "$compiler" --project-root "$project" --source-root src --project-entry Admission.pipe \
        --entry FactoryProof.Admission --cpp-owner "$1" --output "$2"
}

generate "$project/Quantity.json" "$work/Quantity.cpp"
for level in 0 2; do
    "$cxx" -std=c++20 -O"$level" -UNDEBUG -Wall -Wextra -Wpedantic -Werror \
        -frounding-math -fno-fast-math -ffp-contract=off -I"$sdk/include" -I"$project" \
        "$work/Quantity.cpp" "$project/TemporaryQuantityTest.cpp" -o "$work/quantity-$level"
    env -i "$work/quantity-$level"
done

/usr/bin/jq '.source = "Admit"' "$project/Quantity.json" > "$work/forwarded.json"
generate "$work/forwarded.json" "$work/Forwarded.cpp"
"$cxx" -std=c++20 -O2 -UNDEBUG -Wall -Wextra -Wpedantic -Werror \
    -frounding-math -fno-fast-math -ffp-contract=off -I"$sdk/include" -I"$project" \
    "$work/Forwarded.cpp" "$project/TemporaryQuantityTest.cpp" -o "$work/forwarded"
env -i "$work/forwarded"

/usr/bin/jq '.header = "TemporaryNarrowQuantity.h" | .class = "NarrowQuantity"' \
    "$project/Quantity.json" > "$work/narrow.json"
generate "$work/narrow.json" "$work/Narrow.cpp"
if "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -I"$sdk/include" -I"$project" \
    -c "$work/Narrow.cpp" -o "$work/Narrow.o" > "$work/narrow.log" 2>&1; then
    printf 'Factory constructor silently narrowed its validated scalar\n' >&2
    exit 1
fi
grep -i 'narrow' "$work/narrow.log"
test ! -e "$work/Narrow.o"

reject() {
    local filter=$1 expected=$2
    /usr/bin/jq "$filter" "$project/Quantity.json" > "$work/invalid.json"
    if generate "$work/invalid.json" "$work/invalid.cpp" > "$work/rejected.log" 2>&1; then
        printf 'Unexpected factory contract acceptance for %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$expected" "$work/rejected.log"
    test ! -e "$work/invalid.cpp"
}
reject 'del(.errors.TooLarge)' 'factory errors is missing TooLarge'
reject '.errors.Unknown = "unknown"' 'factory errors contains unexpected field Unknown'
reject '.errors.Invalid = 42' 'diagnostic must be text'
reject '.source = "Impure"' 'factory requires one scalar parameter and a synchronous pure method'
reject '.source = "Two"' 'factory requires one scalar parameter and a synchronous pure method'
reject '.source = "NotNumeric"' 'factory requires a checked caller-host numeric export'
reject '.source = "StringError"' 'factory requires a bounded enum error'
reject '.source = "Unit"' 'unsupported factory scalar void'
reject '.name = "Create()"' 'invalid C++ owner identifier'
reject '.header = "../escape.h"' 'path'
printf 'Validated scalar factories, typed outcomes, private construction and allocation bounds passed\n'

generate "$project/Window.json" "$work/Window.cpp"
for level in 0 2; do
    "$cxx" -std=c++20 -O"$level" -UNDEBUG -Wall -Wextra -Wpedantic -Werror \
        -frounding-math -fno-fast-math -ffp-contract=off -I"$sdk/include" -I"$project" \
        "$work/Window.cpp" "$project/TemporaryWindowTest.cpp" -o "$work/window-$level"
    env -i "$work/window-$level"
done
reject '.parameters = []' 'matching bounded scalar parameters'
reject '.parameters = ["int32"]' 'cannot narrow or change scalar kind'
reject '.checkedOutput = "uint32"' 'requires a signed integer payload'
reject '.errorType = "Fault()"' 'invalid C++ owner identifier'
printf 'Typed factory errors, native width checks and validated constructor arguments passed\n'
