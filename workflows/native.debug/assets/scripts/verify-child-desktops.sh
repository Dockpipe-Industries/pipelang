#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Compile and inspect objects only. There is no foreign execution in this gate.
set -euo pipefail
compiler=${1:?Supply pipelang-objectc}
llc=${2:?Supply llc}
sdk=${3:?Supply the process source SDK}
manifest=${4:?Supply the source manifest}
pin=${5:?Supply the reviewed manifest digest}
proof=${6:?Supply a new absolute output directory}
scripts=$(cd "$(dirname "$0")" && pwd -P)
reader="$(dirname "$llc")/llvm-readobj"
mkdir "$proof"

check_target() {
    local target=$1 format=$2 architecture=$3 extension=$4
    local directory="$proof/$target"
    bash "$scripts/verify-child-capabilities.sh" "$compiler" "$llc" "$sdk" "$manifest" "$pin" "$directory" "$target" \
        > "$proof/$target.log"
    for operation in Run Start; do
        local headers="$directory/$operation.headers"
        "$reader" --file-headers "$directory/$operation.$extension" > "$headers"
        grep -Fxq "Format: $format" "$headers"
        grep -Fxq "Arch: $architecture" "$headers"
        grep -Fxq 'AddressSize: 64bit' "$headers"
        if [[ $target != linux-x64 ]]; then
            cmp "$proof/linux-x64/$operation.json" "$directory/$operation.json"
        fi
    done
    echo "$target verified child service declarations and $format objects"
}

check_target linux-x64 elf64-x86-64 x86_64 o
check_target linux-arm64 elf64-littleaarch64 aarch64 o
check_target windows-x64 COFF-x86-64 x86_64 obj
check_target windows-arm64 COFF-ARM64 aarch64 obj
check_target macos-x64 'Mach-O 64-bit x86-64' x86_64 o
check_target macos-arm64 'Mach-O arm64' aarch64 o
