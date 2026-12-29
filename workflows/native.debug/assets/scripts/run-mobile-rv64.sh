#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Verify the same application logic on the existing Linux LP64D ABI.
set -euo pipefail
export LC_ALL=C
compiler=$1
llvm=$2
emulator=$3
proof=$4
assets=$(cd "$(dirname "$0")/.." && pwd -P)
mkdir "$proof"
cd "$proof"
select_source="$assets/../../../examples/native/Select.pipe"
sha256sum "$compiler" "$llvm/llc" "$llvm/llvm-mc" "$llvm/ld.lld" "$emulator" \
    "$select_source" "$assets/Legacy.pipe" "$assets/TelemetryAlarm.pipe" "$assets/mobile-rv64-entry.s" \
    "$assets/mobile-abi.ll" "$assets/telemetry-samples.s" > inputs.sha256
"$compiler" --target linux-rv64gc --describe-target > target.json
pin=$(sha256sum < target.json | cut -d' ' -f1)
triple=riscv64-unknown-linux-gnu
isa=("-mattr=+m,+a,+f,+d,+c,+zicsr,+zifencei" -target-abi=lp64d)
assemble=("$llvm/llvm-mc" -triple="$triple" -filetype=obj "${isa[@]}")
"${assemble[@]}" "$assets/mobile-rv64-entry.s" -o entry.o
"${assemble[@]}" "$assets/telemetry-samples.s" -o samples.o
sed 's/0, 79, 80,/0, 79, 79,/' "$assets/telemetry-samples.s" > altered.s
"${assemble[@]}" altered.s -o altered.o
"$llvm/llc" -mtriple="$triple" -filetype=obj "${isa[@]}" "$assets/mobile-abi.ll" -o checks.o
for profile in debug release; do
    arguments=(--target linux-rv64gc --target-description "$proof/target.json" --target-description-sha256 "$pin"
        --llc "$llvm/llc" --profile "$profile")
    "$compiler" "${arguments[@]}" --source "$select_source" --entry Select.Selection.Select --output "$proof/$profile-select.o"
    "$compiler" "${arguments[@]}" --source "$assets/Legacy.pipe" --entry Legacy.Legacy.Echo --output "$proof/$profile-echo.o"
    "$compiler" "${arguments[@]}" --source "$assets/TelemetryAlarm.pipe" --entry NativeProof.TelemetryAlarm.Alarm.Next \
        --output "$proof/$profile-alarm.o"
    for input in samples altered; do
        binary="$profile-$input"
        "$llvm/ld.lld" -static -m elf64lriscv entry.o checks.o "$input.o" \
            "$profile-select.o" "$profile-echo.o" "$profile-alarm.o" -o "$binary"
        "$llvm/llvm-readelf" -hA "$binary" > "$binary.headers"
        grep -Fq 'double-float ABI' "$binary.headers"
        status=0
        timeout -k 1 5 "$emulator" "./$binary" > "$binary.log" 2>&1 || status=$?
        echo "linux-rv64gc $binary $status" | tee "$binary.status"
        if [[ "$input" == samples ]]; then
            test "$status" = 0
        else
            test "$status" = 12
        fi
        sha256sum "$binary" >> images.sha256
    done
done
sha256sum --check --status inputs.sha256
