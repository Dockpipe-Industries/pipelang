#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
assets=$(cd "$(dirname "$0")/.." && pwd -P)
objects=${1:?Supply the checked package builds}
node=${2:?Supply Node}
proof=${3:?Supply a fresh directory}
mkdir "$proof"
cd "$proof"
for target in wasm32-browser wasm32-wasi wasm32-restricted; do
    for profile in debug release; do
        module="$target-$profile.wasm"
        input="$objects/$target/$profile"
        (cd "$input" && sha256sum --check --status receipt.sha256)
        wasm-ld --no-entry --initial-memory=131072 --max-memory=131072 \
            --export=__heap_base --export-memory --export=CheckedConsumer.Decoder.Adjust.checked.v1 \
            "$input/consumer.o" -o "$module"
        timeout 10 "$node" "$assets/scripts/verify-checked-consumer.mjs" "$module" | tee -a results
        sha256sum "$module" >> programs.sha256
    done
done
