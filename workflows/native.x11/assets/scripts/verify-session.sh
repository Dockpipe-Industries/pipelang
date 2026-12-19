#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
work=$3
project=$(cd "$(dirname "$0")/../session" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
digest=$(sha256sum "$sdk/share/pipelang-model/sdk-manifest.json" | cut -d ' ' -f 1)
mkdir -p "$work"

"$sdk/bin/pipelang-sdk-tool" model-bindings --sdk-prefix "$sdk" \
    --sdk-manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sdk-manifest-sha256 "$digest" \
    --model-compiler "$sdk/bin/pipelang-modelc" --project-root "$project" --source-root src \
    --entry Meter.pipe --namespace generated_meter --output-directory "$work/bindings"

generate() {
    "$compiler" --project-root "$project" --project-entry Meter.pipe --entry Instruments.Meter \
        --cpp-owner "$1" --output "$2"
}

generate "$project/Meter.json" "$work/Meter.cpp"
/usr/bin/jq 'del(.facade)' "$project/Meter.json" > "$work/persistent-only.json"
generate "$work/persistent-only.json" "$work/PersistentOnly.cpp"
"$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread -O2 \
    -I"$sdk/include" -I"$project" -I"$work/bindings" "$work/PersistentOnly.cpp" \
    "$project/TemporaryMeterTest.cpp" -o "$work/persistent-only"
env -i "$work/persistent-only"
for level in 0 2; do
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread -O"$level" \
        -I"$sdk/include" -I"$project" -I"$work/bindings" "$work/Meter.cpp" \
        "$project/TemporaryMeterTest.cpp" -o "$work/meter-$level"
    env -i "$work/meter-$level"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread -O"$level" \
        -I"$sdk/include" -I"$project" -I"$work/bindings" "$work/Meter.cpp" \
        "$project/TemporaryMeterFacadeTest.cpp" -o "$work/meter-facade-$level"
    env -i "$work/meter-facade-$level"
done

reject() {
    local filter=$1 expected=$2
    /usr/bin/jq "$filter" "$project/Meter.json" > "$work/invalid.json"
    if generate "$work/invalid.json" "$work/invalid.cpp" > "$work/rejected.log" 2>&1; then
        printf 'Unexpected session contract acceptance for %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$expected" "$work/rejected.log"
    test ! -e "$work/invalid.cpp"
}
reject '.methods[0].borrow = false' 'borrowed operation requires a parameterless model method'
reject '.methods[0].source = "First"' 'borrowed operation requires a parameterless model method'
reject '.methods[1].source = "Measure"' 'session sequence requires one list parameter'
reject '.methods[1].name = "measure"' 'duplicate session method name'
reject '.methods[0].name = "measure()"' 'invalid C++ owner identifier'
reject '.methods = [.methods[1]]' 'session requires a borrowed callback operation'
reject '.interface = "Instruments.Meter"' 'session requires a single-operation host interface'
reject '.facade.class = "Meter"' 'session facade must name a separate class'
reject '.facade.class = "Meter()"' 'invalid C++ owner identifier'
reject '.facade.extra = true' 'session facade contains unexpected field extra'
reject '.facade.header = "../escape.h"' 'path'
printf 'Synchronous session/facade borrows, fresh scopes, owner confinement and typed results passed\n'
