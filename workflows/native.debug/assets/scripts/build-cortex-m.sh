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
mkdir "$proof"
cd "$proof"
sha256sum "$compiler" "$llc" "$linker" "$llvm/llvm-mc" "$llvm/llvm-objcopy" \
    "$assets/TelemetryAlarm.pipe" "$assets/telemetry-samples.s" \
    "$assets/InterruptProbe.pipe" "$assets/scripts/check-interrupt-contract.sh" \
    "$assets/cortex-m-timer.s" "$assets/cortex-m-timer.ld" > inputs.sha256

reject() {
    local name=$1 reason=$2
    shift 2
    if "$@" > "$name.log" 2>&1; then
        echo "Unexpected success for $target $name" >&2
        exit 1
    fi
    grep -F -- "$reason" "$name.log"
}

check_vectors() {
    local image=$1 symbols=$2
    local vectors
    vectors=$(od -An -v --endian=little -tx4 -N64 "$image") || return 1
    awk '
        NR == FNR && $1 ~ /^[0-9]+:$/ {
            if ($NF == "__stack_top" || $4 == "FUNC")
                address[$NF] = $2
            next
        }
        NR != FNR {
            for (i = 1; i <= NF; i++)
                vector[count++] = $i
        }
        END {
            if (count != 16 || vector[0] != "20004000" || vector[0] != address["__stack_top"] ||
                vector[1] != address["reset"] || vector[14] != address["service"] || vector[15] != address["tick"]) {
                print "unexpected stack, reset or interrupt vector" > "/dev/stderr"
                exit 1
            }
            for (i = 1; i < 16; i++) {
                if (vector[i] !~ /[13579bdf]$/ || (i >= 2 && i < 14 && vector[i] != address["failed"])) {
                    print "unexpected Thumb handler" > "/dev/stderr"
                    exit 1
                }
            }
        }
    ' "$symbols" - <<< "$vectors"
}

cat > substitute <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
cat >/dev/null
cat "$SUBSTITUTE"
EOF
chmod +x substitute

for target in thumbv6m-none thumbv7em-none-eabihf; do
    mkdir "$proof/$target"
    cd "$proof/$target"
    if [[ "$target" == thumbv6m-none ]]; then
        cpu=cortex-m0plus
        triple=thumbv6m-none-eabi
        abi=soft
        flags=0x5000200
        options=()
    else
        cpu=cortex-m4
        triple=thumbv7em-none-eabihf
        abi=hard
        flags=0x5000400
        options=(--defsym=HARD_FLOAT=1)
    fi
    "$compiler" --describe-target --target "$target" > target.json
    jq -e --arg cpu "$cpu" --arg triple "$triple" --arg abi "$abi" '
        .machine.cpu == $cpu and .machine.triple == $triple and .machine.float_abi == $abi and
        .machine.pointer_bits == 32 and .machine.pipelang_int_bits == 64 and
        .environment.name == "freestanding" and .environment.board == null and
        .runtime.profile == "scalar-only" and .runtime.allowed_capabilities == []
    ' target.json
    pin=$(sha256sum < target.json | cut -d' ' -f1)
    arguments=(--target "$target" --target-description "$PWD/target.json" --target-description-sha256 "$pin"
        --source "$assets/TelemetryAlarm.pipe" --entry NativeProof.TelemetryAlarm.Alarm.Next)
    bash "$assets/scripts/check-interrupt-contract.sh" "$compiler" "$llc" "$target" "$PWD/interrupt"
    assemble=("$llvm/llvm-mc" -triple="$triple" -mcpu="$cpu" "${options[@]}" -filetype=obj -I "$assets")
    link=("$linker" -static --no-undefined -T "$assets/cortex-m-timer.ld")
    "${assemble[@]}" "$assets/cortex-m-timer.s" -o timer.o
    for profile in debug release; do
        "$compiler" "${arguments[@]}" --interrupt-max-depth 1 --llc "$llc" --profile "$profile" --output "$PWD/$profile.o"
        "${link[@]}" -Map="$profile.map" timer.o "$profile.o" -o "$profile.elf"
        "$llvm/llvm-readelf" -hASs "$profile.elf" > "$profile.headers"
        grep -Eq "Flags: +$flags$" "$profile.headers"
        "$llvm/llvm-readelf" -hASr "$profile.o" > "$profile.object"
        "$llvm/llvm-objdump" -d "$profile.elf" > "$profile.asm"
        for file in "$profile.o" "$profile.elf"; do
            "$llvm/llvm-nm" --undefined-only "$file" > "$file.undefined"
            test ! -s "$file.undefined"
        done
        "$llvm/llvm-objcopy" -O binary "$profile.elf" "$profile.bin"
        check_vectors "$profile.bin" "$profile.headers"
        # The scalar function has no text relocations. Its input bytes
        # must occur unchanged at the address named by the linker map.
        "$llvm/llvm-objcopy" --dump-section .text="$profile.code" "$profile.o"
        read -r start length < <(awk -v input="$profile.o:(.text)" '$5 == input {print $1, $3}' "$profile.map")
        test "$((16#$length))" -eq "$(wc -c < "$profile.code")"
        cmp -n "$((16#$length))" -i "$((16#$start)):0" "$profile.bin" "$profile.code"
        "$llvm/llvm-objcopy" --dump-section .ARM.exidx="$profile.index" "$profile.o"
        printf '\0\0\0\0\1\0\0\0' | cmp - "$profile.index"
        "$llvm/llvm-size" -A "$profile.elf" > "$profile.size"
        grep -Eq '^\.bss +32 ' "$profile.size"
        sha256sum "$profile.o" "$profile.elf" "$profile.bin" >> images.sha256
    done

    cp release.bin wrong-vector.bin
    dd if=release.bin of=wrong-vector.bin bs=4 skip=14 seek=15 count=1 conv=notrunc status=none
    reject wrong-vector 'unexpected stack, reset or interrupt vector' check_vectors wrong-vector.bin release.headers

    "${assemble[@]}" --defsym=BROKEN_RESTORE=1 "$assets/cortex-m-timer.s" -o broken.o
    "${link[@]}" broken.o release.o -o broken.elf
    sha256sum broken.elf >> images.sha256

    # Define budgets before the script supplies its defaults.
    reject small-stack 'invalid Cortex-M stack reservation' "$linker" --defsym=stack_bytes=120 \
        "${link[@]:1}" timer.o release.o -o small.elf
    reject overlap 'Cortex-M image overlaps reserved stack' "$linker" --defsym=ram_bytes=1048 \
        "${link[@]:1}" timer.o release.o -o overlap.elf
    reject flash 'will not fit in region' "$linker" --defsym=flash_bytes=256 \
        "${link[@]:1}" timer.o release.o -o flash.elf
    [[ ! -e small.elf && ! -e overlap.elf && ! -e flash.elf ]]
    reject runtime 'runtime is unavailable' "$compiler" "${arguments[@]}" --runtime --llc "$llc" --output "$PWD/release.o"
    reject network 'has no runtime for network' "$compiler" --target "$target" --describe-target --target-capabilities network

    printf '\0\0\0\0\0\0\0\200' > unwind.index
    "$llvm/llvm-objcopy" --update-section .ARM.exidx=unwind.index release.o unwind.o
    export SUBSTITUTE="$PWD/unwind.o"
    reject unwind 'cannot require unwinding' "$compiler" "${arguments[@]}" --llc "$proof/substitute" --output "$PWD/release.o"
    if [[ "$abi" == hard ]]; then
        "$llc" -filetype=obj -mtriple="$triple" -mcpu="$cpu" -float-abi=soft "$assets/linux-armv7-vfp.ll" -o soft.o
        export SUBSTITUTE="$PWD/soft.o"
        reject soft 'Expected ELF32 EABI5 Thumb' "$compiler" "${arguments[@]}" --llc "$proof/substitute" --output "$PWD/release.o"
    fi
done

for target in thumbv6m-none thumbv7em-none-eabihf; do
    cd "$proof/$target"
    other=thumbv6m-none
    if [[ "$target" == thumbv6m-none ]]; then
        other=thumbv7em-none-eabihf
    fi
    export SUBSTITUTE="$proof/$other/release.o"
    reject wrong-core 'Expected ELF32 EABI5 Thumb' "$compiler" --target "$target" --llc "$proof/substitute" \
        --source "$assets/TelemetryAlarm.pipe" --entry NativeProof.TelemetryAlarm.Alarm.Next --output "$PWD/release.o"
    sha256sum --check --status images.sha256
done
sha256sum --check --status "$proof/inputs.sha256"
