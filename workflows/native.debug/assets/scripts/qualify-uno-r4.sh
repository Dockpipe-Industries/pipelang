#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Select explicitly inside a bounded offline workflow. Inputs are trusted,
# checksum-verified tools. No board, upload, signing or debug probe.
set -euo pipefail
export LC_ALL=C
sdk=$1
pin=$2
tools=$3
llvm=$4
emulator=$5
proof=$6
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
sha256sum "$compiler" "$assets/TelemetryAlarm.pipe" "$assets/UnoR4Alarm.cpp" \
    "$assets/uno-r4-gpio.s" "$assets/telemetry-samples.s" "$assets/cortex-m-timer.ld" \
    "$scripts/build-cortex-m.sh" "$scripts/"*uno-r4*.sh > "$proof/inputs.sha256"
bash "$scripts/build-cortex-m.sh" "$compiler" "$llvm/llc" "$llvm/ld.lld" "$proof/cortex" \
    > "$proof/cortex.log" 2>&1
input="$proof/cortex/thumbv7em-none-eabihf"
for profile in standard no-usb; do
    output="$proof/$profile"
    mkdir "$output"
    bash "$scripts/build-uno-r4-core.sh" "$tools" "$output/core" "$profile" > "$output/core.log" 2>&1
    bash "$scripts/link-uno-r4.sh" "$tools" "$output/core" "$input" "$output/firmware" \
        > "$output/firmware.log" 2>&1
    bash "$scripts/run-uno-r4-gpio.sh" "$output/core" "$input" "$assets/cortex-m-timer.ld" \
        "$emulator" "$output/simulation" > "$output/simulation.log" 2>&1
    cat "$output/firmware/layout.log" "$output/simulation.log"
done
cmp "$proof/standard/simulation.log" "$proof/no-usb/simulation.log"
(cd "$input" && sha256sum --check --status images.sha256)
sha256sum --check --status "$proof/inputs.sha256"
verify_sdk
