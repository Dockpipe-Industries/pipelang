#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Guest glibc reports paths relative to the ARM64 root. Check the actual
# guest files and keep host paths out of the expected trace.
set -euo pipefail
export LC_ALL=C
sdk=${1:?Supply the installed SDK}
llvm=${2:?Supply the LLVM bin directory}
emulator=${3:?Supply qemu-aarch64-static}
link=${4:?Supply the ARM64 shared link kit}
pin=${5:?Supply its pinned manifest digest}
guest=${6:?Supply the guest runtime root}
services=${7:?Supply the completed service campaign}
proof=${8:?Supply a fresh absolute output path}
scripts=$(cd "$(dirname "$0")" && pwd -P)
assets=$(dirname "$scripts")
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
runtime=libpipelang_native_app_runtime.so.19
mkdir "$proof"
cd "$proof"
readelf -Wl "$link/$runtime" > runtime.headers
grep -Fq GNU_EH_FRAME runtime.headers
readelf -W --dyn-syms "$link/$runtime" > runtime.symbols
grep -Eq "UND +pipelang_native_v19_entry$" runtime.symbols
runner=(env -i "$emulator" -L "$guest")
for profile in debug release; do
    mkdir "$profile"
    output="$proof/$profile"
    "$compiler" --target linux-arm64 --profile "$profile" --llc "$llvm/llc" \
        --linker "$llvm/ld.lld" --source "$assets/ProcessArguments.pipe" \
        --entry NativeProof.ProcessArguments.App.Run --executable --linux-shared-runtime \
        --link-sdk "$link" --link-sdk-sha256 "$pin" --output "$output/app"
    relocated="$proof/relocated $profile"
    mv "$output" "$relocated"
    application="$relocated/app"
    readelf -W --dyn-syms "$application" > "$profile.symbols"
    grep -Eq "OBJECT +GLOBAL +DEFAULT +[0-9]+ +pipelang_native_v19_entry$" "$profile.symbols"
    readelf -Wl "$application" > "$profile.headers"
    readelf -Wd "$application" > "$profile.dynamic"
    grep -Fq '[Requesting program interpreter: /lib/ld-linux-aarch64.so.1]' "$profile.headers"
    grep -Fq 'Library runpath: [$ORIGIN]' "$profile.dynamic"
    grep -Fq "Shared library: [$runtime]" "$profile.dynamic"
    test "$("${runner[@]}" "$application")" = 17
    test "$("${runner[@]}" "$application" --cancel)" = -1
    "${runner[@]}" -E LD_DEBUG=libs "$application" '' 'two words' --source-trace '你好' \
        > "$profile.stdout" 2> "$profile.loader"
    printf '42\n' | cmp - "$profile.stdout"
    status=0
    "${runner[@]}" "$application" "$(printf '\377')" > "$profile.invalid" 2> "$profile.error" || status=$?
    test "$status" = 1
    test ! -s "$profile.invalid"
    grep -Fqi UTF-8 "$profile.error"
    service="$services/linux-arm64-shared/$profile"
    bash "$scripts/check-linux-loaded-libraries.sh" "$guest/system.sha256" "$link/$runtime" \
        "$application" "$profile.loader" "$proof/consumer-$profile" "$guest"
    bash "$scripts/check-linux-loaded-libraries.sh" "$guest/system.sha256" "$link/$runtime" \
        "$service/service" "$service/trace/loader.log" "$proof/service-$profile" "$guest"
done
