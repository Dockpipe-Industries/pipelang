#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
assets=$(cd "$(dirname "$0")/.." && pwd -P)
objects=${1:?Supply the scalar matrix output}
node=${2:?Supply Node}
proof=${3:?Supply a new absolute directory}
mkdir "$proof"
exports=(--export=__heap_base --export-memory)
for method in Add Subtract Multiply Divide Remainder Negate Nested; do
    exports+=("--export=NativeProof.Checked.Math.$method.checked.v1")
done
cd "$proof"
for target in wasm32-browser wasm32-wasi wasm32-restricted; do
    (cd "$objects/$target" && sha256sum --check --status objects.sha256)
    for profile in debug release; do
        module="$target-$profile.wasm"
        wasm-ld --no-entry --initial-memory=131072 --max-memory=131072 "${exports[@]}" \
            "$objects/$target/$profile-"*.o -o "$module"
        timeout 10 "$node" "$assets/scripts/verify-checked.mjs" "$module" "$assets/checked.txt" | tee -a results
        sha256sum "$module" >> programs.sha256
    done
done
