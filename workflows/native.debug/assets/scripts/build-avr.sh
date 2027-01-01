#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
compiler=$1
llc=$2
linker=$3
proof=$4
assets=$(cd "$(dirname "$0")/.." && pwd -P)
llvm=$(dirname "$llc")
select_source="$assets/../../../examples/native/Select.pipe"
mkdir "$proof"
cd "$proof"
sha256sum "$compiler" "$llc" "$linker" "$llvm/llvm-mc" "$llvm/llvm-objcopy" \
    "$select_source" "$assets/Legacy.pipe" "$assets/TelemetryAlarm.pipe" \
    "$assets/telemetry-samples.s" "$assets/avr-telemetry."{ld,s} > inputs.sha256

reject() {
    local name=$1 reason=$2
    shift 2
    if "$@" > "$name.log" 2>&1; then
        echo "Unexpected success for $target $name" >&2
        exit 1
    fi
    grep -F -- "$reason" "$name.log"
}
cat > substitute <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
cat >/dev/null
cat "$SUBSTITUTE"
EOF
chmod +x substitute

build_image() {
    local image=$1 address=$2
    shift 2
    "$llvm/llvm-mc" -triple=avr -mcpu="$cpu" --defsym=STACK_HIGH="$high" "$@" \
        -I "$assets" -filetype=obj "$assets/avr-telemetry.s" -o "$image.start.o"
    "$linker" "${link[@]}" --defsym=sample_address="$address" --defsym=flash_limit="$limit" \
        -Map="$image.map" "$image.start.o" "${objects[@]}" -o "$image.elf"
    "$llvm/llvm-nm" "$image.elf" > "$image.symbols"
    "$llvm/llvm-size" -A "$image.elf" > "$image.size"
    "$llvm/llvm-objdump" --mcpu="$cpu" -d "$image.elf" > "$image.asm"
    "$llvm/llvm-objcopy" -O binary "$image.elf" "$image.bin"
    test "$(wc -c < "$image.bin")" -eq "$((call_address + 6))"
    printf '\000\117\120\117\121\120\106\074\073\120\120\000' |
        cmp -n 12 -i "0:$((address))" - "$image.bin"
    sha256sum "$image.elf" "$image.bin" "$image.symbols" >> images.sha256
}

for cpu in atmega328p atmega2560; do
    target=avr-$cpu
    mkdir "$proof/$target"
    cd "$proof/$target"
    if [[ "$cpu" == atmega328p ]]; then
        high=8
        limit=32256
        call_address=0x1020
        width=2
    else
        high=33
        limit=253952
        call_address=0x21020
        width=3
    fi
    "$compiler" --describe-target --target "$target" > target.json
    jq -e --arg cpu "$cpu" --argjson width "$width" '
        .machine.cpu == $cpu and .machine.abi == "avr-gcc" and .machine.pointer_bits == 16 and
        .machine.return_address_bytes == $width and .machine.program_memory == "harvard" and
        .machine.pipelang_int_bits == 64 and .environment.name == "freestanding" and
        .environment.board == null and .runtime.profile == "scalar-only" and .runtime.allowed_capabilities == []
    ' target.json
    pin=$(sha256sum < target.json | cut -d' ' -f1)
    arguments=(--target "$target" --target-description "$PWD/target.json" --target-description-sha256 "$pin")
    link=(-static --no-undefined --defsym=call_address="$call_address" -T "$assets/avr-telemetry.ld")
    for profile in debug release; do
        objects=()
        for name in Select Legacy TelemetryAlarm; do
            source="$assets/$name.pipe"
            case "$name" in
                Select)
                    source=$select_source
                    entry=Select.Selection.Select
                    ;;
                Legacy) entry=Legacy.Legacy.Echo ;;
                TelemetryAlarm) entry=NativeProof.TelemetryAlarm.Alarm.Next ;;
            esac
            object="$profile.$name.o"
            interrupt=()
            if [[ $name == TelemetryAlarm ]]; then
                interrupt+=(--interrupt-max-depth 1)
            fi
            "$compiler" "${arguments[@]}" "${interrupt[@]}" --source "$source" --entry "$entry" --llc "$llc" \
                --profile "$profile" --output "$PWD/$object"
            "$llvm/llvm-readelf" -hSsr "$object" > "$object.headers"
            "$llvm/llvm-nm" --undefined-only "$object" > "$object.undefined"
            test ! -s "$object.undefined"
            sha256sum "$object" >> images.sha256
            objects+=("$object")
        done
        build_image "$profile" 0x1000
        build_image "$profile-timed" 0x1000 --defsym=TIMED=1
        if [[ $width == 3 ]]; then
            build_image "$profile-far" 0x21000 --defsym=FAR_READ=1
        fi
    done
    build_image stopped 0x1000 --defsym=TIMED=1 --defsym=STOPPED=1
    reject overflow 'AVR application exceeds flash budget' "$linker" "${link[@]}" --defsym=flash_limit=4096 \
        --defsym=sample_address=4096 release.start.o "${objects[@]}" -o overflow.elf
    arguments+=(--source "$assets/TelemetryAlarm.pipe" --entry NativeProof.TelemetryAlarm.Alarm.Next
        --output "$PWD/release.TelemetryAlarm.o")
    reject runtime 'runtime is unavailable' "$compiler" "${arguments[@]}" --runtime --llc "$llc"
    reject network 'has no runtime for network' "$compiler" --target "$target" --describe-target --target-capabilities network
    export SUBSTITUTE="$PWD/alias.o"
    "$llvm/llvm-objcopy" --add-symbol __zero_reg__=2,local release.TelemetryAlarm.o alias.o
    reject alias 'unsupported ELF symbol storage' "$compiler" "${arguments[@]}" --llc "$proof/substitute"
    export SUBSTITUTE="$PWD/import.o"
    printf '.text\n.global test\ntest:\n call malloc\n ret\n' |
        "$llvm/llvm-mc" -triple=avr -mcpu="$cpu" -filetype=obj -o import.o
    reject import 'unavailable external symbol malloc' "$compiler" "${arguments[@]}" --llc "$proof/substitute"
done

for target in avr-atmega328p avr-atmega2560; do
    cd "$proof/$target"
    other=avr-atmega328p
    if [[ "$target" == avr-atmega328p ]]; then
        other=avr-atmega2560
    fi
    export SUBSTITUTE="$proof/$other/release.TelemetryAlarm.o"
    reject wrong-chip "Expected ELF32 for ${target#avr-}" "$compiler" --target "$target" --llc "$proof/substitute" \
        --source "$assets/TelemetryAlarm.pipe" --entry NativeProof.TelemetryAlarm.Alarm.Next --output "$PWD/release.TelemetryAlarm.o"
    sha256sum --check --status images.sha256
done
sha256sum --check --status "$proof/inputs.sha256"
