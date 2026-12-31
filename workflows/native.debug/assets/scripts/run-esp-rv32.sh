#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Link independently compiled PipeLang objects to an Espressif GCC caller on QEMU virt.
set -euo pipefail
export LC_ALL=C
objects=$1
bin=$2
emulator=$3
proof=$4
assets=$(cd "$(dirname "$0")/.." && pwd -P)
prefix="$bin/riscv32-esp-elf"
mkdir "$proof"
"$prefix-g++" --version > "$proof/compiler.txt"
grep -F 'esp-14.2.0_20241119' "$proof/compiler.txt"
sha256sum "$prefix-"{g++,as,ld,nm,objdump,readelf} "$emulator" "$assets/EspRiscVAbi.cpp" \
    "$assets/rv32-virt-vendor.s" "$assets/rv32-virt-vendor.ld" "$assets/telemetry-samples.s" > "$proof/inputs.sha256"

execute() {
    local image=$1 atomics=$2 expected=$3 status=0
    timeout 8 "$emulator" -machine virt -smp 1 -m 32M -bios none -nodefaults -nic none \
        -cpu "rv32,a=$atomics,f=false,d=false,zawrs=false,zfa=false,zfh=false,zfhmin=false" \
        -display none -monitor none -serial none -icount shift=0,sleep=off -kernel "$image" || status=$?
    printf '%s A=%s exit=%d expected=%d\n' "$image" "$atomics" "$status" "$expected" | tee -a runs.log
    test "$status" = "$expected"
}

for target in rv32-c3-none rv32-c6-none; do
    input="$objects/$target"
    (cd "$input" && sha256sum --check --status objects.sha256)
    mkdir "$proof/$target"
    cd "$proof/$target"
    if [[ "$target" == rv32-c3-none ]]; then
        isa=rv32imc_zicsr_zifencei
        atomics=false
    else
        isa=rv32imac_zicsr_zifencei
        atomics=true
    fi
    machine=(-march="$isa" -mabi=ilp32 -mno-relax)
    compile=("$prefix-g++" "${machine[@]}" -msmall-data-limit=0 -mcmodel=medany -ffreestanding
        -fno-exceptions -fno-rtti -fno-stack-protector -fno-builtin -fno-pic -std=c++17 -O2
        -c "$assets/EspRiscVAbi.cpp")
    "$prefix-as" "${machine[@]}" -I "$assets" "$assets/rv32-virt-vendor.s" -o startup.o
    "${compile[@]}" -o plain.o
    "${compile[@]}" -DTEST_ATOMICS -o atomic.o
    "$prefix-nm" -u atomic.o > atomic.undefined
    "$prefix-objdump" -d atomic.o > atomic.asm
    if [[ "$atomics" == true ]]; then
        grep -F 'amoadd.w.aqrl' atomic.asm
    else
        grep -w '__atomic_fetch_add_4' atomic.undefined
    fi
    for profile in debug release; do
        link=("$prefix-ld" --no-relax -static -T "$assets/rv32-virt-vendor.ld" startup.o
            "$input/$profile-"{Select,Legacy,TelemetryAlarm}.o)
        for variant in plain atomic; do
            image="$profile-$variant.elf"
            if [[ "$variant" == atomic && "$atomics" == false ]]; then
                if "${link[@]}" atomic.o -o "$image" 2> "$image.log"; then
                    exit 1
                fi
                grep -F 'undefined reference' "$image.log" | grep -w '__atomic_fetch_add_4'
                test ! -e "$image"
                continue
            fi
            "${link[@]}" "$variant.o" -o "$image"
            "$prefix-readelf" -hlA "$image" > "$image.headers"
            "$prefix-nm" -u "$image" > "$image.undefined"
            test ! -s "$image.undefined"
            execute "$image" "$atomics" 0
            if [[ "$variant" == atomic ]]; then
                execute "$image" false 2
            fi
            sha256sum "$image" >> images.sha256
        done
    done
    (cd "$input" && sha256sum --check --status objects.sha256)
done
sha256sum --check --status "$proof/inputs.sha256"
