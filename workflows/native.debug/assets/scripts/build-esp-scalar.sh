#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Scalar ABI checks only. No ESP-IDF startup, board or runtime is selected.
set -euo pipefail
export LC_ALL=C
compiler=$1
llc=$2
proof=$3
family=$4
case "$family" in
    rv32) targets=(rv32-c3-none rv32-c6-none) ;;
    xtensa) targets=(xtensa-esp32-none xtensa-esp8266-none) ;;
    *) exit 1 ;;
esac
assets=$(cd "$(dirname "$0")/.." && pwd -P)
llvm=$(dirname "$llc")
select_source="$assets/../../../examples/native/Select.pipe"
mkdir "$proof"
cd "$proof"
sha256sum "$compiler" "$llc" "$llvm/llvm-objcopy" "$select_source" "$assets/Legacy.pipe" \
    "$assets/TelemetryAlarm.pipe" > inputs.sha256
if [[ $family == xtensa ]]; then
    sha256sum "$assets/Checked.pipe" >> inputs.sha256
fi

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

for target in "${targets[@]}"; do
    mkdir "$proof/$target"
    cd "$proof/$target"
    architecture=riscv32
    triple=riscv32-unknown-none-elf
    abi=ilp32
    unavailable='ESP-IDF runtime unavailable'
    if [[ "$family" == xtensa ]]; then
        architecture=xtensa
        triple=xtensa-esp-unknown-elf
        unavailable='Xtensa board runtime unavailable'
    fi
    case "$target" in
        rv32-c3-none)
            soc=esp32c3
            isa=rv32imc_zicsr_zifencei
            arch=rv32i2p1_m2p0_c2p0_zicsr2p0_zifencei2p0
            ;;
        rv32-c6-none)
            soc=esp32c6
            isa=rv32imac_zicsr_zifencei
            arch=rv32i2p1_m2p0_a2p1_c2p0_zicsr2p0_zifencei2p0
            ;;
        xtensa-esp32-none)
            soc=esp32
            isa=lx6
            abi=windowed
            ;;
        xtensa-esp8266-none)
            soc=esp8266
            isa=l106
            abi=call0
            ;;
    esac
    "$compiler" --target "$target" --describe-target > target.json
    jq -e --arg target "$target" --arg soc "$soc" --arg isa "$isa" \
        --arg abi "$abi" --arg architecture "$architecture" --arg triple "$triple" '
        .id == $target and .machine.soc == $soc and .machine.isa == $isa and
        .machine.abi == $abi and .machine.architecture == $architecture and
        .machine.float_abi == "soft" and .machine.pointer_bits == 32 and
        .machine.triple == $triple and .machine.pipelang_int_bits == 64 and
        .runtime.profile == "scalar-only" and .runtime.allowed_capabilities == [] and
        .environment.name == "freestanding" and .environment.board == null and .environment.sysroot == null
    ' target.json
    pin=$(sha256sum < target.json | cut -d' ' -f1)
    arguments=(--target "$target" --target-description "$PWD/target.json" --target-description-sha256 "$pin")
    for profile in debug release; do
        if [[ $family == xtensa ]]; then
            # The object validator refuses nonzero constants in the literal pool.
            "$compiler" "${arguments[@]}" --checked-scalar-v1 --source "$assets/Checked.pipe" \
                --entry NativeProof.Checked.Math.FoldedConstant --llc "$llc" \
                --profile "$profile" --output "$PWD/$profile-folded.o"
            sha256sum "$profile-folded.o" >> objects.sha256
        fi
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
            object="$profile-$name.o"
            interrupt=()
            if [[ $name == TelemetryAlarm ]]; then
                interrupt+=(--interrupt-max-depth 1)
            fi
            "$compiler" "${arguments[@]}" "${interrupt[@]}" --source "$source" --entry "$entry" --llc "$llc" \
                --profile "$profile" --output "$PWD/$object"
            "$llvm/llvm-objcopy" --dump-section .pipelang.platform="$object.marker" "$object"
            printf '%s' "$soc" | cmp - "$object.marker"
            /usr/bin/readelf -hA "$object" > "$object.headers"
            if [[ "$family" == rv32 ]]; then
                grep -Fq 'RVC, soft-float ABI' "$object.headers"
                grep -Fq "Tag_RISCV_arch: \"$arch\"" "$object.headers"
                grep -Fq 'Tag_RISCV_stack_align: 16-bytes' "$object.headers"
            else
                grep -Fq 'Tensilica Xtensa Processor' "$object.headers"
                "$llvm/llvm-objdump" --mcpu="$soc" -d "$object" > "$object.asm"
                if [[ "$abi" == windowed ]]; then
                    grep -E -q '\bentry\b' "$object.asm"
                    grep -E -q '\bretw\b' "$object.asm"
                else
                    grep -E -q '\bret\b' "$object.asm"
                fi
            fi
            "$llvm/llvm-nm" --undefined-only "$object" > "$object.undefined"
            test ! -s "$object.undefined"
            sha256sum "$object" >> objects.sha256
        done
    done
    reject rtos "$unavailable" "$compiler" --target "${target%-none}" --describe-target
    for service in network synchronization filesystem; do
        reject "$service" "has no runtime for $service" "$compiler" --target "$target" --describe-target \
            --target-capabilities "$service"
    done
    reject runtime 'runtime is unavailable' "$compiler" "${arguments[@]}" --runtime --llc "$llc" \
        --source "$select_source" --entry Select.Selection.Select --output "$PWD/release-Select.o"
done

for target in "${targets[@]}"; do
    cd "$proof/$target"
    other=${targets[0]}
    if [[ "$target" == "$other" ]]; then
        other=${targets[1]}
    fi
    args=(--target "$target" --source "$select_source" --entry Select.Selection.Select
        --output "$PWD/release-Select.o" --llc "$proof/substitute")
    descriptor="$proof/$other/target.json"
    pin=$(sha256sum < "$descriptor" | cut -d' ' -f1)
    reject settings 'target description does not match' "$compiler" "${args[@]}" \
        --target-description "$descriptor" --target-description-sha256 "$pin"
    donor="$proof/$other/release-Select.o"
    "$llvm/llvm-objcopy" --update-section .pipelang.platform=release-Select.o.marker "$donor" wrong-isa.o
    "$llvm/llvm-objcopy" --update-section .pipelang.platform="$donor.marker" release-Select.o wrong-chip.o
    "$llvm/llvm-objcopy" --remove-section .pipelang.platform release-Select.o missing.o
    cp release-Select.o flags.o
    printf '\002' | dd of=flags.o bs=1 seek=36 conv=notrunc status=none
    for bad in wrong-isa wrong-chip missing flags; do
        export SUBSTITUTE="$PWD/$bad.o"
        reason='chip marker'
        if [[ "$family" == xtensa && "$bad" == wrong-isa ]]; then
            reason='Xtensa entry does not match'
        fi
        reject "$bad" "$reason" "$compiler" "${args[@]}"
    done
    sha256sum --check --status objects.sha256
done
sha256sum --check --status "$proof/inputs.sha256"
