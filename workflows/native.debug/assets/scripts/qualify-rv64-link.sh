#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
sdk=${1:?Supply the installed SDK}
pin=${2:?Supply its manifest digest}
cross=${3:?Supply the extracted RV64 cross tools}
llvm=${4:?Supply the LLVM bin directory}
emulator=${5:?Supply qemu-riscv64-static}
proof=${6:?Supply a fresh absolute output path}
assets=$(cd "$(dirname "$0")/.." && pwd -P)
model="$sdk/share/pipelang-model"
compiler="$model/native-application/pipelang-objectc"
target=linux-rv64gc-hosted
runtime="$model/cross/$target"
library=libpipelang_native_app_runtime.so.19
guest="$cross/usr/riscv64-linux-gnu"
gcc="$cross/usr/lib/gcc-cross/riscv64-linux-gnu/13"
runner=(env -i "$emulator" -L "$guest")
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$model/sdk-manifest.json" --sha256 "$pin"
mkdir "$proof"
cd "$proof"

manifest() (
    cd "$1"
    local files=(crt* lib*)
    "$sdk/bin/pipelang-sdk-tool" manifest --prefix "$PWD" --manifest "$PWD/link-sdk.json" --roots "${files[@]}" >&2
    sha256sum < link-sdk.json | cut -d' ' -f1
)

run_arguments() {
    local name=$1 expected=$2 status=0
    shift 2
    timeout 10 "${runner[@]}" "$output/arguments" "$@" > "$output/$name.out" 2> "$output/$name.err" || status=$?
    if [[ $name == malformed ]]; then
        test "$status" = 1
        test ! -s "$output/$name.out"
        grep -Fiq 'UTF-8' "$output/$name.err"
    else
        test "$status" = 0
        test ! -s "$output/$name.err"
        printf '%s\n' "$expected" | cmp - "$output/$name.out"
    fi
    printf '%s %s %s %s\n' "$mode" "$profile" "$name" "$status" >> arguments.log
}

service=(--source "$assets/RestrictedService.pipe" --entry NativeProof.RestrictedService.App.Run)
for mode in static shared; do
    link="$proof/$mode kit"
    mkdir "$link"
    cp -L "$guest/lib/"{crt1.o,crti.o,crtn.o} "$gcc/crtend.o" "$link/"
    options=()
    if [[ $mode == static ]]; then
        cp -L "$gcc/"{crtbeginT.o,libstdc++.a,libgcc.a,libgcc_eh.a} "$guest/lib/"{libc.a,libm.a} \
            "$runtime/libpipelang_native_app_runtime.a" "$link/"
    else
        cp -L "$gcc/crtbegin.o" "$guest/lib/libc.so.6" "$runtime/$library" "$link/"
        options+=(--linux-shared-runtime)
    fi
    digest=$(manifest "$link")
    description="$proof/$mode.json"
    "$compiler" --target "$target" --describe-target --target-capabilities filesystem,synchronization \
        --link-sdk-sha256 "$digest" > "$description"
    signature=$(sha256sum < "$description" | cut -d' ' -f1)
    build=("$compiler" --target "$target" --llc "$llvm/llc" --linker "$llvm/ld.lld" --executable
        --link-sdk "$link" --link-sdk-sha256 "$digest" --target-description "$description"
        --target-description-sha256 "$signature" "${options[@]}")
    for profile in debug release; do
        output="$proof/$mode $profile"
        mkdir staging
        "${build[@]}" --profile "$profile" "${service[@]}" --output "$proof/staging/service"
        "${build[@]}" --profile "$profile" --source "$assets/ProcessArguments.pipe" \
            --entry NativeProof.ProcessArguments.App.Run --output "$proof/staging/arguments"
        mv staging "$output"
        run_arguments empty 17
        run_arguments mixed 42 '' 'two words' --source-trace '你好'
        run_arguments malformed 1 $'\xff'
        if [[ $mode == shared ]]; then
            "${runner[@]}" -E LD_DEBUG=libs "$output/arguments" > "$output/result" 2> "$output/loader.log"
            printf '17\n' | cmp - "$output/result"
            bash "$assets/scripts/check-linux-loaded-libraries.sh" "$assets/rv64-linux-guest.sha256" \
                "$runtime/$library" "$output/arguments" "$output/loader.log" "$output/loaded" "$guest"
        fi
        bash "$assets/scripts/exercise-linux-service.sh" "$proof" "$target-$mode" "$profile" "$output" "${runner[@]}"
        sha256sum "$mode $profile/"{service,arguments} >> images.sha256
    done
done
test "$(wc -l < runs.log)" = 28
test "$(wc -l < arguments.log)" = 12

# Re-pin each damaged kit. A stale checksum alone cannot exercise the ABI checks.
reject_input() {
    local label=$1 file=$2 diagnostic=$3 status=0
    local changed
    changed=$(manifest "$link")
    test "$changed" != "$original"
    "$compiler" --target "$target" --executable --llc "$llvm/llc" --linker "$llvm/ld.lld" \
        --target-capabilities filesystem,synchronization --link-sdk "$link" --link-sdk-sha256 "$changed" \
        "${options[@]}" "${service[@]}" --output "$proof/$mode release/service" > "$label.log" 2>&1 || status=$?
    test "$status" = 1
    grep -Fq -- "$diagnostic" "$label.log"
    mv "$proof/original" "$link/$file"
    test "$(manifest "$link")" = "$original"
    sha256sum --check --status images.sha256
}

link="$proof/static kit"
mode=static
options=()
original=$(manifest "$link")
cp "$link/crt1.o" original
printf '\003' | dd of="$link/crt1.o" bs=1 seek=48 conv=notrunc status=none
reject_input float crt1.o 'RV64 Linux startup ABI mismatch: crt1.o'
cp "$link/crtend.o" original
sed -i 's/_zmmul1p0/_zmmul2p0/g' "$link/crtend.o"
reject_input isa crtend.o 'RV64 Linux startup ABI mismatch: crtend.o'
archive=libpipelang_native_app_runtime.a
cp "$link/$archive" original
cp "$link/crt1.o" wrong.o
printf '\003' | dd of=wrong.o bs=1 seek=48 conv=notrunc status=none
"$llvm/llvm-ar" rcs "$link/$archive" wrong.o
reject_input mixed "$archive" 'runtime member wrong.o at offset'

link="$proof/shared kit"
mode=shared
options=(--linux-shared-runtime)
original=$(manifest "$link")
for file in "$library" libc.so.6; do
    cp "$link/$file" original
    printf '\003' | dd of="$link/$file" bs=1 seek=48 conv=notrunc status=none
    reject_input "$file" "$file" "RV64 Linux shared library ABI mismatch: $file"
done
