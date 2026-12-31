#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Linux user-mode emulation checks the exported scalar ABI only.
set -euo pipefail
export LC_ALL=C
build=$1
llvm=$2
qemu=$3
loader_arm64=$4
loader_x64=$5
proof=$6
assets=$(cd "$(dirname "$0")/.." && pwd -P)
mkdir "$proof"
sha256sum "$qemu/qemu-aarch64-static" "$qemu/qemu-x86_64-static" "$loader_arm64" "$loader_x64" \
    "$assets/mobile-abi.ll" "$assets/telemetry-samples.s" "$assets/linux-"{arm64,x64}-entry.s > "$proof/inputs.sha256"

for target in android-arm64 android-x64; do
    mkdir "$proof/$target"
    cd "$proof/$target"
    if [[ "$target" == android-arm64 ]]; then
        cpu=aarch64
        entry=linux-arm64-entry.s
        loader=$loader_arm64
    else
        cpu=x86_64
        entry=linux-x64-entry.s
        loader=$loader_x64
    fi
    triple=$cpu-unknown-linux-gnu
    "$llvm/llvm-mc" -filetype=obj -triple="$triple" "$assets/$entry" -o entry.o
    "$llvm/llvm-mc" -filetype=obj -triple="$triple" "$assets/telemetry-samples.s" -o samples.o
    sed 's/0, 79, 80,/0, 79, 79,/' "$assets/telemetry-samples.s" > altered.s
    "$llvm/llvm-mc" -filetype=obj -triple="$triple" altered.s -o altered.o
    "$llvm/llc" -filetype=obj -mtriple="$triple" -relocation-model=pic "$assets/mobile-abi.ll" -o checks.o
    for profile in debug release; do
        library="$build/$target/$profile"
        (cd "$library" && sha256sum --check --status artifacts.sha256)
        for input in samples altered; do
            binary="$profile-$input"
            "$llvm/ld.lld" -pie -z now -z noexecstack --dynamic-linker="$loader" \
                entry.o checks.o "$input.o" "$library/libProbe.so" -o "$binary"
            "$llvm/llvm-readelf" -d "$binary" > "$binary.dynamic"
            grep -Fq 'Shared library: [libProbe.so]' "$binary.dynamic"
            status=0
            timeout -k 1 5 "$qemu/qemu-$cpu-static" "$loader" --inhibit-cache \
                --library-path "$library" "./$binary" > "$binary.log" 2>&1 || status=$?
            echo "$target $binary $status" | tee "$binary.status"
            if [[ "$input" == samples ]]; then
                test "$status" = 0
            else
                test "$status" = 12
            fi
        done
        (cd "$library" && sha256sum --check --status artifacts.sha256)
    done
done
sha256sum --check --status "$proof/inputs.sha256"
