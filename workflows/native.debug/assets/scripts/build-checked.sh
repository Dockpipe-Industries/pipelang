#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
assets=$(cd "$(dirname "$0")/.." && pwd -P)
bundle=${1:?Supply a verified checked scalar SDK bundle}
proof=${2:?Supply a new absolute directory}
sdk="$bundle/Installed SDK"
model="$sdk/share/pipelang-model"
compiler="$model/native-application/pipelang-objectc"
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$model/sdk-manifest.json" --sha256 "$(<"$bundle/host.pin")"
bash "$assets/scripts/stage-checked.sh" "$proof"
for target in avr-atmega328p avr-atmega2560 linux-x64 linux-i686-sse2-hosted linux-arm64 linux-rv64gc-hosted; do
    mkdir "$proof/$target"
    cd "$proof/$target"
    "$compiler" --describe-target --target "$target" --target-capabilities none > target.json
    jq -e '.machine.pipelang_int_bits == 64 and .runtime.allowed_capabilities == []' target.json > /dev/null
    digest=$(sha256sum < target.json | cut -c1-64)
    common=(--target "$target" --target-description "$PWD/target.json" --target-description-sha256 "$digest"
            --llc "$(command -v llc)")
    if [[ $target == avr-* ]]; then
        high=8
        if [[ $target == avr-atmega2560 ]]; then
            high=33
        fi
        llvm-mc -triple=avr -mcpu="${target#avr-}" --defsym=STACK_HIGH="$high" -filetype=obj "$assets/checked.s" -o start.o
        llvm-mc -triple=avr -mcpu="${target#avr-}" -filetype=obj "$proof/vectors.s" -o table.o
    fi
    for profile in debug release; do
        echo "$target $profile"
        objects=()
        for method in Add Subtract Multiply Divide Remainder Negate Nested; do
            output="$profile-$method.o"
            timeout 20 "$compiler" "${common[@]}" --source "$assets/Checked.pipe" --entry "NativeProof.Checked.Math.$method" \
                --profile "$profile" --checked-scalar-v1 --output "$PWD/$output"
            llvm-nm --undefined-only "$output" > "$output.undefined"
            if [[ -s "$output.undefined" ]]; then
                cat "$output.undefined" >&2
                exit 1
            fi
            llvm-nm --defined-only --extern-only --just-symbol-name "$output" > "$output.symbols"
            printf 'NativeProof.Checked.Math.%s.checked.v1\n' "$method" | cmp - "$output.symbols"
            objects+=("$output")
        done
        if [[ $target == linux-* ]]; then
            output="$profile-Unused.o"
            timeout 20 "$compiler" "${common[@]}" --source "$assets/Unused.pipe" --entry NativeProof.Unused.Probe.Run \
                --profile "$profile" --checked-scalar-v1 --output "$PWD/$output"
            llvm-nm --undefined-only "$output" > "$output.undefined"
            test ! -s "$output.undefined"
            objects+=("$output")
        fi
        sha256sum "${objects[@]}" >> objects.sha256
        if [[ $target == avr-* ]]; then
            ld.lld -static --no-undefined -T "$assets/checked.ld" -Map="$profile.map" \
                start.o table.o "${objects[@]}" -o "$profile.elf"
            llvm-objcopy -O binary "$profile.elf" "$profile.bin"
            test "$(wc -c < "$profile.bin")" = 28368
            llvm-objcopy -I binary -O ihex "$profile.bin" "$profile.hex"
            llvm-size -A "$profile.elf" > "$profile.size"
            sha256sum "$profile.elf" "$profile.bin" "$profile.hex" >> programs.sha256
        fi
    done
done
