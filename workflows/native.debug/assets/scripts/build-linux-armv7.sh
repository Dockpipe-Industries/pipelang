#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C

compiler=$1
llc=$2
select_source=$3
proof=$4
linker=$5
assets=$(cd "$(dirname "$0")/.." && pwd -P)
llvm=$(dirname "$llc")
mkdir "$proof"
cd "$proof"
sha256sum "$compiler" "$llc" "$select_source" "$linker" "$llvm/llvm-mc" "$llvm/llvm-objcopy" \
    "$assets/Legacy.pipe" "$assets/TelemetryAlarm.pipe" "$assets/telemetry-samples.s" \
    "$assets/linux-armv7-entry.s" "$assets/linux-armv7-vfp.ll" > inputs.sha256

target=linux-armv7-a
"$compiler" --describe-target --target "$target" > target.json
jq -e '
    .id == "linux-armv7-a" and .machine.architecture == "arm" and
    .machine.pointer_bits == 32 and .machine.pipelang_int_bits == 64 and
    .machine.abi == "aapcs32-vfp" and .machine.isa == "armv7-a" and
    .machine.cpu == "cortex-a7" and .machine.float_abi == "hard" and
    .machine.triple == "armv7-unknown-linux-gnueabihf" and
    .machine.byte_order == "little" and .machine.object_format == "elf" and
    .environment.name == "linux-gnu" and .runtime.profile == "scalar-only" and
    .runtime.triple == "" and .runtime.allowed_capabilities == []
' target.json
pin=$(sha256sum < target.json | cut -d' ' -f1)
description=(--target-description "$proof/target.json" --target-description-sha256 "$pin")

"$llvm/llvm-mc" -triple=armv7-unknown-linux-gnueabihf -mcpu=cortex-a7 -I "$assets" \
    -filetype=obj "$assets/linux-armv7-entry.s" -o entry.o
"$llc" -mcpu=cortex-a7 -float-abi=hard -filetype=obj "$assets/linux-armv7-vfp.ll" -o vfp.o
# Keep hard-float file attributes but override one function's convention.
# The execution check must catch this mismatch at the call boundary.
sed 's/^define double /define arm_aapcscc double /' "$assets/linux-armv7-vfp.ll" > base-pcs.ll
"$llc" -mcpu=cortex-a7 -float-abi=hard -filetype=obj base-pcs.ll -o base-pcs.o

inspect() {
    local file=$1
    "$llvm/llvm-readelf" -hA "$file" > "$file.headers"
    grep -Eq 'Machine: +ARM$' "$file.headers"
    grep -Eq 'Class: +ELF32$' "$file.headers"
    grep -Fq 'Description: AAPCS VFP' "$file.headers"
    grep -Fq 'Description: VFPv4' "$file.headers"
    "$llvm/llvm-nm" --undefined-only "$file" > "$file.undefined"
    test ! -s "$file.undefined"
    "$llvm/llvm-objdump" -d "$file" > "$file.asm"
}

compile() {
    local name=$1 source=$2 symbol=$3
    local object="$profile-$name.o"
    "$compiler" --target "$target" "${description[@]}" --profile "$profile" --llc "$llc" \
        --source "$source" --entry "$symbol" --output "$proof/$object"
    inspect "$object"
    grep -Fq 'Value: cortex-a7' "$object.headers"
}

for profile in debug release; do
    compile select "$select_source" Select.Selection.Select
    compile echo "$assets/Legacy.pipe" Legacy.Legacy.Echo
    compile alarm "$assets/TelemetryAlarm.pipe" NativeProof.TelemetryAlarm.Alarm.Next
    "$linker" -m armelf_linux_eabi -static -z noexecstack --no-undefined -Map="$profile.map" \
        -o "$profile" vfp.o entry.o "$profile-select.o" "$profile-echo.o" "$profile-alarm.o"
    inspect "$profile"
    "$linker" -m armelf_linux_eabi -static -z noexecstack --no-undefined \
        -o "$profile-base-pcs" base-pcs.o entry.o "$profile-select.o" "$profile-echo.o" "$profile-alarm.o"
    inspect "$profile-base-pcs"
    grep -Eq 'Flags: +0x5000400$' "$profile.headers"
    "$llvm/llvm-readelf" -l "$profile" > "$profile.segments"
    if grep -E 'INTERP|DYNAMIC' "$profile.segments"; then
        exit 1
    fi
done
"$llvm/llvm-dwarfdump" --debug-info debug-select.o > debug.dwarf
grep -F 'addr_size = 0x04' debug.dwarf
grep -w 'accepted' debug.dwarf
sha256sum debug release debug-base-pcs release-base-pcs *.o > artifacts.sha256

reject() {
    local name=$1 reason=$2
    shift 2
    if "$compiler" --target "$target" "$@" > "$name.log" 2>&1; then
        echo "Unexpectedly accepted $name" >&2
        exit 1
    fi
    grep -F -- "$reason" "$name.log"
    sha256sum --check --status artifacts.sha256
}

common=(--source "$select_source" --entry Select.Selection.Select --output "$proof/debug-select.o")
for service in filesystem network host native process synchronization; do
    reject "$service" "$target has no runtime for $service" --describe-target --target-capabilities "$service"
done
reject runtime "runtime is unavailable for $target" "${common[@]}" --llc "$llc" --runtime
reject executable "--executable is unavailable for $target" --source "$select_source" \
    --entry Select.Selection.Select --output "$proof/debug" --llc "$llc" --executable
reject link-kit 'scalar-only target has no application link SDK' --describe-target --link-sdk-sha256 "$pin"
for change in 'cpu=cortex-a9' 'float_abi=soft' 'abi=aapcs32'; do
    key=${change%%=*}
    jq --arg key "$key" --arg value "${change#*=}" '.machine[$key] = $value' target.json > "$key.json"
    digest=$(sha256sum < "$key.json" | cut -d' ' -f1)
    reject "$key" 'canonical build settings' "${common[@]}" --llc "$llc" \
        --target-description "$proof/$key.json" --target-description-sha256 "$digest"
done

# Keep the input IR and EABI version fixed while changing the backend.
cat > substitute <<'EOF'
#!/bin/bash
set -euo pipefail
options=()
for option in "$@"; do
    case "$CONTROL:$option" in
        soft:-float-abi=hard) option=-float-abi=soft ;;
        other-core:-mcpu=cortex-a7) option=-mcpu=cortex-a9 ;;
    esac
    options+=("$option")
done
"$REAL_LLC" "${options[@]}" > "$CANDIDATE"
if [[ "$CONTROL" == missing ]]; then
    "$(dirname "$REAL_LLC")/llvm-objcopy" --remove-section=.ARM.attributes "$CANDIDATE"
fi
cat "$CANDIDATE"
EOF
chmod +x substitute
export REAL_LLC="$llc"
for profile in debug release; do
    for control in soft other-core missing; do
        export CONTROL="$control" CANDIDATE="$proof/$profile-$control.o"
        reject "$profile-$control" 'Expected ELF32 EABI5 Cortex-A7' "${common[@]}" \
            "${description[@]}" --profile "$profile" --llc "$proof/substitute"
        "$llvm/llvm-readelf" -hA "$CANDIDATE" > "$CANDIDATE.headers"
        grep -Eq 'Flags: +0x5000000$' "$CANDIDATE.headers"
    done
done
sha256sum --check --status inputs.sha256
echo 'ARMv7 hard-float object and static link checks passed.'
