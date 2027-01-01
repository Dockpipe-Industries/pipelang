#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C

compiler=$1
llc=$2
select_source=$3
proof=$4
cxx=$5
linker=$6
assets=$(cd "$(dirname "$0")/.." && pwd -P)
llvm=$(dirname "$llc")
mkdir "$proof"
cd "$proof"
sha256sum "$compiler" "$llc" "$cxx" "$linker" "$select_source" "$assets/Legacy.pipe" \
    "$assets/TelemetryAlarm.pipe" "$assets/LinuxI686.cpp" > inputs.sha256

target=linux-i686
"$compiler" --describe-target --target "$target" > target.json
jq -e '
    .id == "linux-i686" and .machine.architecture == "x86" and
    .machine.pointer_bits == 32 and .machine.pipelang_int_bits == 64 and
    .machine.abi == "sysv-ilp32" and .machine.isa == "i686" and
    .machine.triple == "i686-unknown-linux-gnu" and .machine.float_abi == "x87" and
    .machine.byte_order == "little" and .machine.object_format == "elf" and
    .environment.name == "linux-gnu" and .runtime.profile == "scalar-only" and
    .runtime.triple == "" and .runtime.allowed_capabilities == []
' target.json
pin=$(sha256sum < target.json | cut -d' ' -f1)
description=(--target-description "$proof/target.json" --target-description-sha256 "$pin")
"$cxx" -std=c++20 -m32 -march=i686 -ffreestanding -fno-exceptions -fno-rtti -fno-pie \
    -fno-stack-protector -nostdinc -Wall -Wextra -Werror -O2 -c "$assets/LinuxI686.cpp" -o entry.o

compile() {
    local name=$1 source=$2 symbol=$3
    local object="$proof/$profile-$name.o"
    "$compiler" --source "$source" --entry "$symbol" --target "$target" "${description[@]}" \
        --llc "$llc" --profile "$profile" --output "$object"
    "$llvm/llvm-readobj" --file-headers --symbols "$object" > "$profile-$name.headers"
    grep -Fx 'Format: elf32-i386' "$profile-$name.headers"
    "$llvm/llvm-nm" --undefined-only "$object" > "$profile-$name.undefined"
    test ! -s "$profile-$name.undefined"
    "$llvm/llvm-objdump" -d "$object" > "$profile-$name.asm"
}

for profile in debug release; do
    compile select "$select_source" Select.Selection.Select
    compile echo "$assets/Legacy.pipe" Legacy.Legacy.Echo
    compile alarm "$assets/TelemetryAlarm.pipe" NativeProof.TelemetryAlarm.Alarm.Next
    "$linker" -static -m elf_i386 -z noexecstack -Map="$profile.map" -o "$profile" \
        entry.o "$profile-select.o" "$profile-echo.o" "$profile-alarm.o"
    "$llvm/llvm-readobj" --program-headers --file-headers "$profile" > "$profile.headers"
    grep -Fx 'Format: elf32-i386' "$profile.headers"
    if grep -E 'PT_INTERP|PT_DYNAMIC' "$profile.headers"; then
        exit 1
    fi
    "$llvm/llvm-nm" --undefined-only "$profile" > "$profile.undefined"
    test ! -s "$profile.undefined"
done
"$llvm/llvm-dwarfdump" --debug-info debug-select.o > debug.dwarf
grep -F 'addr_size = 0x04' debug.dwarf
grep -w 'accepted' debug.dwarf
sha256sum debug release *.o > artifacts.sha256

reject() {
    local name=$1 reason=$2
    shift 2
    if "$compiler" --target "$target" "$@" > "$name.log" 2>&1; then
        echo "Unexpectedly accepted $name" >&2
        exit 1
    fi
    grep -F -- "$reason" "$name.log"
    sha256sum -c --status artifacts.sha256
}

for service in filesystem process network host native synchronization; do
    reject "$service" "linux-i686 has no runtime for $service" --describe-target --target-capabilities "$service"
done
reject link-kit 'scalar-only target has no application link SDK' --describe-target --link-sdk-sha256 "$pin"
common=(--source "$select_source" --entry Select.Selection.Select)
reject runtime 'runtime is unavailable for linux-i686' "${common[@]}" --runtime --llc "$llc" --output "$proof/debug-select.o"
reject executable '--executable is unavailable for linux-i686' "${common[@]}" --executable --llc "$llc" --output "$proof/debug"
for donor in linux-x64 rv32imc-none; do
    "$compiler" --describe-target --target "$donor" --target-capabilities none > "$donor.json"
    digest=$(sha256sum < "$donor.json" | cut -d' ' -f1)
    reject "description-$donor" 'canonical build settings' "${common[@]}" --llc "$llc" \
        --target-description "$proof/$donor.json" --target-description-sha256 "$digest" --output "$proof/debug-select.o"
done

# Exercise object identity separately from description admission.
cat > substitute <<'EOF'
#!/bin/bash
set -euo pipefail
cat >/dev/null
cat "$SUBSTITUTE_OBJECT"
EOF
chmod +x substitute
for donor in linux-x64 rv32imc-none; do
    export SUBSTITUTE_OBJECT="$proof/$donor.o"
    "$compiler" --target "$donor" "${common[@]}" --llc "$llc" --output "$SUBSTITUTE_OBJECT"
    reject "object-$donor" 'relocatable object for linux-i686' "${common[@]}" "${description[@]}" \
        --llc "$proof/substitute" --output "$proof/debug-select.o"
done
sha256sum --check --status inputs.sha256
echo 'Linux i686 static links verified. Execution requires a separate runner.'
