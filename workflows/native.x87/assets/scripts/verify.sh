#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
compiler=$1
proof=$2
include=${3:-$PWD/sdk/pipeview/model/native/include}
assets=$(cd "$(dirname "$0")/.." && pwd -P)
mkdir "$proof"
jq -n --rawfile source "$assets/ExtendedObservation.pipe" '{
    protocol: "pipelang.native-model-project.v1",
    entry: "NativeProof.ExtendedObservation",
    namespace: "reference",
    modules: [{name: "NativeProof.ExtendedObservation", path: "ExtendedObservation.pipe", source: $source}]
}' > "$proof/input.json"
"$compiler" < "$proof/input.json" > "$proof/model.json"
jq -er 'select(.ok) | .header' "$proof/model.json" > "$proof/Model.hpp"
jq -er 'select(.ok) | .types_header' "$proof/model.json" > "$proof/Types.hpp"
for level in 0 2; do
    /usr/bin/c++ -std=c++20 -O"$level" -pthread -Wall -Wextra -Wpedantic -Werror \
        -frounding-math -fno-fast-math -ffp-contract=off \
        -I "$include" -I "$proof" \
        "$assets/TemporaryExtendedObservation.cpp" -o "$proof/test-$level"
    timeout 20 "$proof/test-$level"
done
for effect in pure async; do
    jq --arg effect "$effect" '.modules[0].source |= (
        if $effect == "async" then
            sub("public uint32 Observe"; "public async Task<Result<uint32,string>> Observe")
        else
            sub("public uint32 Observe"; "public pure uint32 Observe")
        end)' \
        "$proof/input.json" > "$proof/$effect.json"
    "$compiler" < "$proof/$effect.json" > "$proof/$effect.result.json" || true
    jq -e '.ok == false' "$proof/$effect.result.json" > /dev/null
    rg -Fq 'synchronous nonparallel effect' "$proof/$effect.result.json"
done
