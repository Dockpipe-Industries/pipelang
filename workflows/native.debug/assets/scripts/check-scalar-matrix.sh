#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
assets=$(cd "$(dirname "$0")/.." && pwd -P)
sdk=${1:?Supply the installed SDK}
esp=${2:?Supply the Espressif LLVM bin directory}
proof=${3:?Supply a new absolute directory}
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir "$proof"
test "$(sort -u "$assets/checked-targets.txt" | wc -l)" = 30
failed=0
while read -r target; do
    echo "$target"
    mkdir "$proof/$target"
    cd "$proof/$target"
    llc=$(command -v llc)
    nm=$(command -v llvm-nm)
    if [[ $target == xtensa-* ]]; then
        llc="$esp/llc"
        nm="$esp/llvm-nm"
    fi
    "$compiler" --describe-target --target "$target" --target-capabilities none > target.json
    jq -e --arg id "$target" '.id == $id and .runtime.allowed_capabilities == []' target.json > /dev/null
    pin=$(sha256sum < target.json | cut -c1-64)
    extension=o
    if [[ $target == windows-* ]]; then
        extension=obj
    fi
    for profile in debug release; do
        for method in Add Subtract Multiply Divide Remainder Negate Nested; do
            output="$profile-$method.$extension"
            if ! timeout 20 "$compiler" --source "$assets/Checked.pipe" --target "$target" \
                --target-description "$PWD/target.json" --target-description-sha256 "$pin" \
                --entry "NativeProof.Checked.Math.$method" --profile "$profile" --checked-scalar-v1 \
                --llc "$llc" --output "$PWD/$output" > "$output.log" 2>&1; then
                echo "$target $output failed" >> "$proof/failures"
                failed=1
                continue
            fi
            "$nm" --undefined-only --just-symbol-name "$output" > "$output.undefined"
            if [[ $target == wasm32-* ]]; then
                printf '__stack_pointer\n' | cmp - "$output.undefined"
            elif [[ -s "$output.undefined" ]]; then
                echo "$target $output imports" >> "$proof/failures"
                failed=1
            fi
            sha256sum "$output" >> objects.sha256
        done
    done
done < "$assets/checked-targets.txt"
exit "$failed"
