#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
sdk=${1:?Supply an installed SDK}
pin=${2:?Supply the manifest SHA-256}
llvm=${3:?Supply the LLVM bin directory}
qemu=${4:?Supply the QEMU static bin directory}
proof=${5:?Supply a fresh absolute output path}
assets=$(cd "$(dirname "$0")/.." && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" \
    --manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sha256 "$pin"
mkdir "$proof"
cd "$proof"
sha256sum "$compiler" "$llvm/"{llc,ld.lld,llvm-mc} "$assets/"{Legacy.pipe,scalar-wire.ll.in,linux-arm64-entry.s} \
    "$assets/scripts/qualify-scalar-wire.sh" > inputs.sha256

run_case() {
    local name=$1 expected=$2 status=0
    "$llvm/llc" "$optimization" -mtriple="$triple" "${flags[@]}" -filetype=obj "$name.ll" -o "$name.o"
    "$llvm/ld.lld" -static -e _start entry.o "$name.o" echo.o -o "$name"
    local identity
    identity=$(od -An -tu1 -j4 -N2 "$name" | xargs)
    test "$identity" = "$expected_identity"
    timeout 5 "$runner" "./$name" || status=$?
    printf '%s %s %s %d\n' "$cpu" "$profile" "$name" "$status" | tee -a "$proof/runs.log"
    test "$status" = "$expected"
}

for cpu in arm armeb aarch64 aarch64_be; do
    # ELF class and data encoding bytes, checked independently of LLVM.
    case "$cpu" in
        arm) expected_identity="1 1" ;;
        armeb) expected_identity="1 2" ;;
        aarch64) expected_identity="2 1" ;;
        aarch64_be) expected_identity="2 2" ;;
    esac
    runner="$qemu/qemu-$cpu-static"
    sha256sum "$runner" >> "$proof/inputs.sha256"
    flags=()
    if [[ $cpu == arm* ]]; then
        triple="${cpu}v7-unknown-linux-gnueabihf"
        flags=(-mcpu=cortex-a7 -float-abi=hard -mattr=+strict-align)
        target=linux-armv7-a
    else
        triple="$cpu-unknown-linux-gnu"
        target=linux-arm64
    fi
    for profile in debug release; do
        optimization=-O0
        if [[ $profile == release ]]; then
            optimization=-O2
        fi
        mkdir -p "$proof/$cpu/$profile"
        cd "$proof/$cpu/$profile"
        if [[ $cpu == arm* ]]; then
            cat > entry.s <<'ASM'
.syntax unified
.arm
.globl _start
_start:
    bl run_checks
    mov r7, #1
    svc #0
ASM
        else
            cp "$assets/linux-arm64-entry.s" entry.s
        fi
        "$llvm/llvm-mc" -triple="$triple" -filetype=obj entry.s -o entry.o
        if [[ $cpu == armeb || $cpu == aarch64_be ]]; then
            # Big-endian guests are LLVM layout oracles only.
            little=false
            opposite=true
            cat > echo.ll <<'IR'
define i64 @Legacy.Legacy.Echo(i64 %input) {
    ret i64 %input
}
IR
            "$llvm/llc" "$optimization" -mtriple="$triple" "${flags[@]}" -filetype=obj echo.ll -o echo.o
        else
            little=true
            opposite=false
            "$compiler" --target "$target" --describe-target > target.json
            jq -e '.machine.byte_order == "little"' target.json > /dev/null
            "$compiler" --target "$target" --profile "$profile" --llc "$llvm/llc" \
                --source "$assets/Legacy.pipe" --entry Legacy.Legacy.Echo --output "$PWD/echo.o"
        fi
        sed "s/LITTLE_ENDIAN/$little/g" "$assets/scalar-wire.ll.in" > wire.ll
        sed "s/LITTLE_ENDIAN/$opposite/g" "$assets/scalar-wire.ll.in" > wrong-input.ll
        sed "/%encoded =/s/LITTLE_ENDIAN/$opposite/; s/LITTLE_ENDIAN/$little/g" \
            "$assets/scalar-wire.ll.in" > wrong-output.ll
        sed 's/%returned = call/%original = call/; /%original = call/a\    %returned = xor i64 %original, 1' wire.ll > wrong-pointer.ll
        sed '/^guards:/a\    store volatile i8 0, ptr %tail' wire.ll > overrun.ll
        run_case wire 0
        run_case wrong-pointer 11
        run_case wrong-input 12
        run_case wrong-output 13
        run_case overrun 14
        sha256sum *.o wire wrong-pointer wrong-input wrong-output overrun > images.sha256
    done
done
