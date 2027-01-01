#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Invoke inside a bounded offline job with verified inputs and fresh output.
set -euo pipefail
export LC_ALL=C
sdk=$1
pin=$2
tools=$3
dependencies=$4
llvm=$5
emulator=$6
proof=$7
scripts=$(cd "$(dirname "$0")" && pwd -P)
assets=$(dirname "$scripts")
mkdir "$proof"
export PATH="$llvm:$PATH"
verify_sdk() {
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" \
        --manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sha256 "$pin"
}
verify_sdk
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
sha256sum "$compiler" "$assets/TelemetryAlarm.pipe" "$assets/telemetry-samples.s" \
    "$assets/stm32/"* "$scripts/build-cortex-m.sh" "$scripts/"*stm32.sh > "$proof/inputs.sha256"
bash "$scripts/build-cortex-m.sh" "$compiler" "$llvm/llc" "$llvm/ld.lld" "$proof/cortex" \
    > "$proof/cortex.log" 2>&1
input="$proof/cortex/thumbv7em-none-eabihf"
bash "$scripts/build-stm32.sh" "$dependencies" "$tools" "$input" "$proof/images" \
    > "$proof/build.log" 2>&1
bash "$scripts/run-stm32.sh" "$proof/images" "$emulator" "$proof/simulation"
(cd "$input" && sha256sum --check --status images.sha256)
sha256sum --check --status "$proof/inputs.sha256"
verify_sdk
