#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
assets=$(cd "$(dirname "$0")/.." && pwd -P)
build=${1:?Supply the checked consumer builds}
links=${2:?Supply the hosted corpus links directory}
i686=${3:?Supply the i686 link directory}
emulators=${4:?Supply the directory with static QEMU user emulators}
proof=${5:?Supply a new absolute directory}
mkdir "$proof"
for target in linux-x64 linux-i686-sse2-hosted linux-arm64 linux-rv64gc-hosted; do
    link="$links/$target"
    runner=()
    case "$target" in
        linux-x64)
            flags=(--target=x86_64-linux-gnu)
            machine=elf_x86_64
            ;;
        linux-i686-sse2-hosted)
            flags=(--target=i686-linux-gnu -msse2)
            machine=elf_i386
            link="$i686"
            ;;
        linux-arm64)
            flags=(--target=aarch64-linux-gnu)
            machine=aarch64linux
            runner=("$emulators/qemu-aarch64-static")
            ;;
        linux-rv64gc-hosted)
            flags=(--target=riscv64-linux-gnu -march=rv64gc -mabi=lp64d)
            machine=elf64lriscv
            runner=("$emulators/qemu-riscv64-static")
            ;;
    esac
    input="$build/$target"

    mkdir "$proof/$target"
    cd "$proof/$target"
    sha256sum "$link"/*.o "$link"/*.a "${runner[@]}" > inputs.sha256
    clang++ "${flags[@]}" -std=c++20 -O1 -Wall -Wextra -Wpedantic -Werror -I"$build" \
        -c "$assets/CheckedConsumer.cpp" -o driver.o
    for profile in debug release; do
        (cd "$input/$profile" && sha256sum --check --status receipt.sha256)
        ld.lld -static -m "$machine" "$link/"{crt1,crti,crtbeginT}.o driver.o \
            "$input/$profile/consumer.o" --start-group "$link/"*.a --end-group \
            "$link/"{crtend,crtn}.o -o "$profile"
        sha256sum "$profile" >> programs.sha256
        timeout 10 "${runner[@]}" "./$profile"
        echo "$target $profile passed six threshold and two overflow cases" | tee -a results
    done
    sha256sum --check --status inputs.sha256
done
