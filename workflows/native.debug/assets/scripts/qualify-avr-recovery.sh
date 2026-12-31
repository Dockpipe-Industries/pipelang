#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Offline simulation only. Never load these fixtures on a device.
set -euo pipefail
export LC_ALL=C
sdk=${1:?Supply the installed SDK}
pin=${2:?Supply the SDK manifest digest}
llvm=${3:?Supply the LLVM bin directory}
simulator=${4:?Supply the simavr executable}
proof=${5:?Supply a fresh absolute output path}
assets=$(cd "$(dirname "$0")/.." && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
verify_sdk() {
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" \
        --manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sha256 "$pin"
}
verify_sdk
mkdir "$proof"
cd "$proof"
sha256sum "$compiler" "$simulator" "$llvm/"{llvm-mc,llvm-objcopy,llc,ld.lld,llvm-nm} \
    "$assets/"{avr-recovery.s,avr-telemetry.ld,telemetry-samples.s,TelemetryAlarm.pipe} \
    "$assets/scripts/qualify-avr-recovery.sh" > inputs.sha256

run_image() {
    local name=$1 expected=$2 status=0
    # The firmware services the watchdog in its final idle loop. The host
    # bounds execution and checks the complete UART stream for extra resets.
    timeout -k 1 1 "$simulator" -m "$cpu" -f 16000000 "$name.hex" > "$name.log" 2>&1 || status=$?
    test "$status" = 124
    grep -F $'\033[32m' "$name.log" > "$name.output"
    printf '\033[32mC12.\n\033[0m\033[32m%s.\n' "$expected" | cmp - "$name.output"
    printf '%s %s C12 %s\n' "$cpu" "$name" "$expected" | tee -a "$proof/runs.log"
}

for cpu in atmega328p atmega2560; do
    target=avr-$cpu
    mkdir "$proof/$target"
    cd "$proof/$target"
    high=8
    limit=32256
    if [[ $cpu == atmega2560 ]]; then
        high=33
        limit=253952
    fi
    "$compiler" --target "$target" --describe-target > target.json
    description=$(sha256sum < target.json | cut -d ' ' -f 1)
    for profile in debug release; do
        "$compiler" --target "$target" --target-description "$PWD/target.json" \
            --target-description-sha256 "$description" --source "$assets/TelemetryAlarm.pipe" \
            --entry NativeProof.TelemetryAlarm.Alarm.Next --interrupt-max-depth 1 \
            --profile "$profile" --llc "$llvm/llc" --output "$PWD/$profile.o"
        sha256sum "$profile.o" >> images.sha256
        for variant in recovery fed no-wrap; do
            name="$profile-$variant"
            options=()
            case "$variant" in
                recovery) expected=W001012220120 ;;
                fed)
                    options+=(--defsym=FEED_STALL=1)
                    expected=H
                    ;;
                no-wrap)
                    options+=(--defsym=NO_WRAP=1)
                    expected=WT
                    ;;
            esac
            "$llvm/llvm-mc" -triple=avr -mcpu="$cpu" --defsym=STACK_HIGH="$high" "${options[@]}" \
                -I "$assets" -filetype=obj "$assets/avr-recovery.s" -o "$name.start.o"
            "$llvm/ld.lld" -static --no-undefined --defsym=call_address=0x1020 --defsym=sample_address=4096 \
                --defsym=flash_limit="$limit" -T "$assets/avr-telemetry.ld" -Map="$name.map" \
                "$name.start.o" "$profile.o" -o "$name.elf"
            "$llvm/llvm-nm" --undefined-only "$name.elf" > "$name.undefined"
            test ! -s "$name.undefined"
            "$llvm/llvm-objcopy" -O binary "$name.elf" "$name.bin"
            test "$(wc -c < "$name.bin")" -eq 4108
            "$llvm/llvm-objcopy" -I binary -O ihex "$name.bin" "$name.hex"
            sha256sum "$name.elf" "$name.bin" "$name.hex" >> images.sha256
            run_image "$name" "$expected"
        done
    done
    sha256sum --check --status images.sha256
done
sha256sum --check --status "$proof/inputs.sha256"
verify_sdk
