#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
compiler=$1
llvm=$(dirname "$2")
linker=$3
proof=$4
assets=$(cd "$(dirname "$0")/.." && pwd -P)
select_source="$assets/../../../examples/native/Select.pipe"
mkdir "$proof"
cd "$proof"
sha256sum "$compiler" "$llvm/llc" "$llvm/llvm-mc" "$llvm/llvm-objdump" "$linker" \
    "$assets/Legacy.pipe" "$assets/TelemetryAlarm.pipe" "$select_source" "$assets/i586-pc."{s,ld} \
    "$assets/mobile-abi.ll" "$assets/freebsd-x64-entry.s" "$assets/telemetry-samples.s" > inputs.sha256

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
instruction_check="$assets/scripts/check-i586-pc.awk"
sha256sum "$instruction_check" >> inputs.sha256

build_pc() {
    local output=$1 startup=$2
    "$linker" -static --no-undefined -m elf_i386 -T "$assets/i586-pc.ld" \
        -Map="$output.map" "$startup" "${objects[@]}" -o "$output.elf"
    "$llvm/llvm-readelf" -lS "$output.elf" > "$output.layout"
    "$llvm/llvm-nm" "$output.elf" > "$output.symbols"
    "$llvm/llvm-objdump" --no-show-raw-insn -d "$output.elf" > "$output.asm"
    awk -f "$instruction_check" "$output.asm"
    "$llvm/llvm-objcopy" --dump-section .multiboot="$output.header" "$output.elf"
    printf '\002\260\255\033\000\000\000\000\376\117\122\344' | cmp - "$output.header"
    awk '
        $3 == ".multiboot" {header = ($6 == "001000")}
        $1 == "LOAD" {
            loads++
            if ($0 ~ /W *E/) exit 1
        }
        END {if (!header || loads != 4) exit 1}
    ' "$output.layout"
    sha256sum "$output.elf" "$output.symbols" >> artifacts.sha256
}

for target in bare-i586 freebsd-x64; do
    mkdir "$proof/$target"
    cd "$proof/$target"
    "$compiler" --target "$target" --describe-target > target.json
    jq -e --arg target "$target" '
        .id == $target and .runtime.profile == "scalar-only" and .runtime.allowed_capabilities == [] and
        .environment.board == null and .environment.sysroot == null and .machine.pipelang_int_bits == 64 and
        .machine.object_format == "elf" and
        (if $target == "bare-i586" then
            .environment.name == "freestanding" and .machine.abi == "cdecl" and
            .machine.isa == "i586" and .machine.cpu == "pentium" and .machine.pointer_bits == 32 and
            .machine.float_abi == "soft" and .machine.triple == "i586-unknown-none-elf"
        else
            .environment.name == "freebsd" and .environment.deployment_floor == "14.0" and
            .machine.abi == "sysv-lp64" and .machine.pointer_bits == 64 and
            .machine.triple == "x86_64-unknown-freebsd14.0"
        end)
    ' target.json
    pin=$(sha256sum < target.json | cut -d' ' -f1)
    arguments=(--target "$target" --target-description "$PWD/target.json" --target-description-sha256 "$pin")
    triple=$(jq -r .machine.triple target.json)
    assemble=("$llvm/llvm-mc" -triple="$triple" -filetype=obj -I "$assets")
    if [[ "$target" == bare-i586 ]]; then
        assemble+=(-mcpu=pentium)
        "${assemble[@]}" "$assets/i586-pc.s" -o startup.o
        "${assemble[@]}" --defsym=BAD_RESTORE=1 "$assets/i586-pc.s" -o broken.o
        "${assemble[@]}" --defsym=BAD_SAMPLE=1 "$assets/i586-pc.s" -o altered.o
    else
        "${assemble[@]}" "$assets/freebsd-x64-entry.s" -o startup.o
        "${assemble[@]}" "$assets/telemetry-samples.s" -o samples.o
        "$llvm/llc" -mtriple="$triple" -filetype=obj "$assets/mobile-abi.ll" -o checks.o
    fi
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
            object="$profile-$name.o"
            interrupt=()
            if [[ $name == TelemetryAlarm && $target != freebsd-x64 ]]; then
                interrupt+=(--interrupt-max-depth 1)
            fi
            "$compiler" "${arguments[@]}" "${interrupt[@]}" --source "$source" --entry "$entry" --llc "$llvm/llc" \
                --profile "$profile" --output "$PWD/$object"
            "$llvm/llvm-readelf" -hSs "$object" > "$object.headers"
            "$llvm/llvm-objcopy" --dump-section .pipelang.platform="$object.marker" "$object"
            printf '%s' "$triple" | cmp - "$object.marker"
            "$llvm/llvm-nm" --undefined-only "$object" > "$object.undefined"
            test ! -s "$object.undefined"
            "$llvm/llvm-dwarfdump" --verify "$object" > "$object.dwarf"
            sha256sum "$object" >> artifacts.sha256
            objects+=("$object")
        done
        if [[ "$target" == bare-i586 ]]; then
            build_pc "$profile" startup.o
        else
            "$linker" -m elf_x86_64_fbsd -static --no-undefined -z noexecstack -e _start \
                startup.o samples.o checks.o "${objects[@]}" -o "$profile.elf"
            "$llvm/llvm-readelf" -hlS "$profile.elf" > "$profile.layout"
            grep -Fq 'UNIX - FreeBSD' "$profile.layout"
            grep -Eq 'Type: +EXEC' "$profile.layout"
            if grep -Eq 'INTERP|DYNAMIC' "$profile.layout"; then
                exit 1
            fi
            sha256sum "$profile.elf" >> artifacts.sha256
        fi
    done
    if [[ "$target" == bare-i586 ]]; then
        build_pc broken broken.o
        build_pc altered altered.o
        printf '.text\ncmovnel %%eax, %%edx\n' | "$llvm/llvm-mc" -triple=i686-unknown-none-elf -filetype=obj -o cmov.o
        "$llvm/llvm-objdump" --no-show-raw-insn -d cmov.o > cmov.asm
        reject cmov 'unreviewed i586 instruction' awk -f "$instruction_check" cmov.asm
    fi
done

# Confirm independent identification in both directions, even though
# Pentium and Pentium Pro relocatables use the same ELF machine code.
for target in linux-i686 linux-x64; do
    mkdir "$proof/$target"
    cd "$proof/$target"
    "$compiler" --target "$target" --describe-target > target.json
    "$compiler" --target "$target" --llc "$llvm/llc" --source "$select_source" \
        --entry Select.Selection.Select --profile release --output "$PWD/release-Select.o"
    sha256sum release-Select.o > artifacts.sha256
done
for target in bare-i586 freebsd-x64 linux-i686 linux-x64; do
    cd "$proof/$target"
    case "$target" in
        bare-i586) other=linux-i686 ;;
        freebsd-x64) other=linux-x64 ;;
        linux-i686) other=bare-i586 ;;
        linux-x64) other=freebsd-x64 ;;
    esac
    descriptor="$proof/$other/target.json"
    pin=$(sha256sum < "$descriptor" | cut -d' ' -f1)
    args=(--target "$target" --source "$select_source" --entry Select.Selection.Select --output "$PWD/release-Select.o")
    reject settings 'target description does not match' "$compiler" "${args[@]}" --llc "$llvm/llc" \
        --target-description "$descriptor" --target-description-sha256 "$pin"
    export SUBSTITUTE="$proof/$other/release-Select.o"
    reject foreign "relocatable object for $target" "$compiler" "${args[@]}" --llc "$proof/substitute"
    if [[ "$target" == bare-i586 || "$target" == freebsd-x64 ]]; then
        reject runtime 'runtime is unavailable' "$compiler" "${args[@]}" --llc "$llvm/llc" --runtime
        for service in process network filesystem synchronization; do
            reject "$service" "has no runtime for $service" "$compiler" --target "$target" --describe-target \
                --target-capabilities "$service"
        done
        "$llvm/llvm-objcopy" --remove-section .pipelang.platform release-Select.o unmarked.o
        export SUBSTITUTE="$PWD/unmarked.o"
        reject unmarked 'Expected ELF object tagged' "$compiler" "${args[@]}" --llc "$proof/substitute"
        sed -e 's/freebsd14/freebsd13/' -e 's/i586/i686/' release-Select.o.marker > other.marker
        "$llvm/llvm-objcopy" --update-section .pipelang.platform=other.marker release-Select.o mislabeled.o
        export SUBSTITUTE="$PWD/mislabeled.o"
        reject mislabeled 'Expected ELF object tagged' "$compiler" "${args[@]}" --llc "$proof/substitute"
    fi
    sha256sum --check --status artifacts.sha256
done
sha256sum --check --status "$proof/inputs.sha256"
