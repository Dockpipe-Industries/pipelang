#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Scalar ABI checks only. No vendor startup, board or runtime is selected.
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
sha256sum "$compiler" "$llc" "$llvm/llvm-objcopy" "$select_source" "$assets/Legacy.pipe" \
    "$assets/TelemetryAlarm.pipe" "$assets/rv64-virt-trap.s" "$assets/telemetry-samples.s" \
    "$assets/rv32-virt-vendor.ld" "$linker" "$llvm/llvm-mc" > inputs.sha256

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

target=rv64imafc-none
"$compiler" --target "$target" --describe-target > target.json
jq -e '
    .id == "rv64imafc-none" and .machine.abi == "lp64f" and .machine.isa == "rv64imafc" and
    .machine.float_abi == "single" and .machine.architecture == "riscv64" and
    .machine.pointer_bits == 64 and .machine.pipelang_int_bits == 64 and
    .machine.triple == "riscv64-unknown-none-elf" and
    .environment.name == "freestanding" and .environment.board == null and
    .runtime.profile == "scalar-only" and .runtime.allowed_capabilities == []
' target.json
assemble=("$llvm/llvm-mc" -triple=riscv64-unknown-none-elf "-mattr=+m,+a,+f,+c,+zicsr"
    -target-abi=lp64f -filetype=obj -I "$assets")
"${assemble[@]}" "$assets/rv64-virt-trap.s" -o start.o
sed 's/^    mret$/    j fail/' "$assets/rv64-virt-trap.s" > broken.s
"${assemble[@]}" broken.s -o broken.o
pin=$(sha256sum < target.json | cut -d' ' -f1)
arguments=(--target "$target" --target-description "$PWD/target.json" --target-description-sha256 "$pin")
for profile in debug release; do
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
        readelf -hA "$object" > "$object.headers"
        grep -Fq 'RVC, single-float ABI' "$object.headers"
        grep -Fq 'Tag_RISCV_stack_align: 16-bytes' "$object.headers"
        grep -Fq 'Tag_RISCV_arch: "rv64i2p1_m2p0_a2p1_f2p2_c2p0_zicsr2p0"' "$object.headers"
        sha256sum "$object" >> objects.sha256
    done
    link=("$linker" -static --no-relax -T "$assets/rv32-virt-vendor.ld"
        "$profile-"{Select,Legacy,TelemetryAlarm}.o)
    for entry in start broken; do
        image="$profile-$entry.elf"
        "${link[@]}" "$entry.o" -o "$image"
        "$llvm/llvm-nm" -u "$image" > "$image.undefined"
        test ! -s "$image.undefined"
        readelf -hA "$image" > "$image.headers"
        grep -Fq 'RVC, single-float ABI' "$image.headers"
        grep -Fq 'Tag_RISCV_arch: "rv64i2p1_m2p0_a2p1_f2p2_c2p0_zicsr2p0"' "$image.headers"
        sha256sum "$image" >> images.sha256
    done
done

reject board 'K210 board runtime unavailable' "$compiler" --target rv64-bare --describe-target
for service in network filesystem synchronization; do
    reject "$service" "has no runtime for $service" "$compiler" --target "$target" --describe-target \
        --target-capabilities "$service"
done
args=(--source "$select_source" --entry Select.Selection.Select --profile release)
"$compiler" --target linux-rv64gc "${args[@]}" --llc "$llc" --output "$PWD/linux.o"
reject linux-link 'floating-point ABI' "$linker" -static --no-relax -T "$assets/rv32-virt-vendor.ld" start.o linux.o \
    release-Legacy.o release-TelemetryAlarm.o -o incompatible.elf
cp linux.o foreign-isa.o
printf '\003' | dd of=foreign-isa.o bs=1 seek=48 conv=notrunc status=none
cp release-Select.o soft.o
printf '\001' | dd of=soft.o bs=1 seek=48 conv=notrunc status=none
printf 'heap' > state
"$llvm/llvm-objcopy" --add-section .data=state --set-section-flags .data=alloc,data release-Select.o state.o
cat > import.s <<'EOF'
.attribute 4, 16
.attribute 5, "rv64i2p1_m2p0_a2p1_f2p2_c2p0_zicsr2p0"
.text
.globl Select.Selection.Select
.type Select.Selection.Select,@function
Select.Selection.Select:
    tail malloc
EOF
"${assemble[@]}" import.s -o import.o
# A 32-bit reader would silently ignore these high words.
table=$(readelf -h release-Select.o | awk '/Start of section headers:/ {print $5}')
text_index=$(readelf -SW release-Select.o | sed -n 's/^ *\[ *\([0-9]*\)\] \.text .*/\1/p')
[[ "$table" =~ ^[0-9]+$ && "$text_index" =~ ^[0-9]+$ ]]
for field in offset size; do
    position=24
    if [[ "$field" == size ]]; then
        position=32
    fi
    cp release-Select.o "$field.o"
    printf '\001' | dd of="$field.o" bs=1 seek="$((table + text_index * 64 + position + 4))" \
        conv=notrunc status=none
done
for bad in linux foreign-isa soft state import offset size; do
    reason='ABI lp64f'
    case "$bad" in
        offset|size) reason='invalid ELF section extent' ;;
        state) reason='unexpected runtime section .data' ;;
        import) reason='unavailable external symbol malloc' ;;
    esac
    export SUBSTITUTE="$PWD/$bad.o"
    reject "$bad" "$reason" "$compiler" "${arguments[@]}" "${args[@]}" --llc "$PWD/substitute" \
        --output "$PWD/release-Select.o"
done
sha256sum --check --status inputs.sha256 objects.sha256 images.sha256
