#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
assets=$(cd "$(dirname "$0")/.." && pwd -P)
sdk=${1:?Supply the installed SDK directory}
proof=${2:?Supply a completed build directory}
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
cd "$proof"
mkdir controls
cd controls

{
    echo 'module Limit;'
    echo 'public Class Budget {'
    echo '    public static pure int Run(int value, int divisor) {'
    echo '        var total = value;'
    for index in {1..16}; do
        echo '        total = total / divisor;'
    done
    echo '        return total;'
    echo '    }'
    echo '}'
} > Limit.pipe

for target in avr-atmega328p avr-atmega2560 linux-x64 linux-i686-sse2-hosted linux-arm64 linux-rv64gc-hosted; do
    input="$proof/$target"
    digest=$(sha256sum < "$input/target.json" | cut -c1-64)
    common=(--target "$target" --target-description "$input/target.json" --target-description-sha256 "$digest"
            --llc "$(command -v llc)" --output "$PWD/current.o")
    fixture=(--source "$assets/Checked.pipe" --entry NativeProof.Checked.Math.Add)
    cp "$input/release-Add.o" current.o
    reject() {
        local name=$1 message=$2 status=0
        shift 2
        timeout 20 "$compiler" "${common[@]}" "$@" > "$target-$name.log" 2>&1 || status=$?
        test "$status" = 1
        grep -F "$message" "$target-$name.log"
        cmp current.o "$input/release-Add.o"
    }
    reject legacy 'native scalar backend supports comparison operators only' "${fixture[@]}"
    reject runtime 'requires a scalar object' "${fixture[@]}" --checked-scalar-v1 --runtime
    reject interrupt 'requires a scalar object' "${fixture[@]}" --checked-scalar-v1 --interrupt-max-depth 2
    reject budget 'exceed the bounded evaluation cost' --source "$PWD/Limit.pipe" --entry Limit.Budget.Run --checked-scalar-v1
done
