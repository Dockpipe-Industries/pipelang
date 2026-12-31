#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
sdk=${1:?Supply the installed SDK}
pin=${2:?Supply the manifest SHA-256}
llvm=${3:?Supply the LLVM bin directory}
emulator=${4:?Supply qemu-aarch64-static}
x64=${5:?Supply the x64 link kit}
arm64=${6:?Supply the ARM64 link kit}
proof=${7:?Supply a fresh absolute output path}
variants=(linux-x64 linux-arm64)
if [[ $# == 9 || $# == 12 ]]; then
    shared_link=${8:?Supply the x64 shared link kit}
    shared_pin=${9:?Supply its independent digest}
    variants+=(linux-x64-shared)
    if [[ $# == 12 ]]; then
        guest_link=${10:?Supply the ARM64 shared link kit}
        guest_pin=${11:?Supply its independent digest}
        guest_root=${12:?Supply the ARM64 runtime sysroot}
        (
            cd "$guest_root"
            printf "%s  system.sha256\n" c99cb5582ed44b96a271c0427806de1ec123077ed52e22eb0e3de1582c1fda5e | sha256sum --check --status
            sed "s|  /|  ./|" system.sha256 | sha256sum --check --strict --status
            cmp lib/libc.so.6 "$guest_link/libc.so.6"
        )
        variants+=(linux-arm64-shared)
    fi
elif [[ $# != 7 ]]; then
    echo "Expected 7 base inputs, 9 with x64 shared, or 12 with both shared targets" >&2
    exit 2
fi
assets=$(cd "$(dirname "$0")/.." && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" \
    --manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sha256 "$pin"
mkdir "$proof"
cd "$proof"
account=$(id -u)
test "$account" -ne 0
{
    id
    grep -E '^(CapEff|NoNewPrivs):' /proc/self/status
} > account.log
grep -Eq '^CapEff:[[:space:]]+0+$' account.log
grep -Eq '^NoNewPrivs:[[:space:]]+1$' account.log
umask 077

sha256sum "$compiler" "$llvm/"{llc,ld.lld,llvm-readobj} "$emulator" "$assets/RestrictedService.pipe" \
    "$assets/scripts/qualify-linux-service.sh" > inputs.sha256
verify_shared_load() {
    local runtime=libpipelang_native_app_runtime.so.19
    local application="$results/service"
    local status=0
    cmp "$link/$runtime" "$results/$runtime"
    grep -Fq PT_INTERP headers.log
    grep -Fq PT_DYNAMIC headers.log
    grep -Fq "$runtime" headers.log
    mkdir isolated
    cp service isolated/
    "${runner[@]}" "$results/isolated/service" first > isolated/loader.out 2> isolated/loader.err || status=$?
    test "$status" = 127
    test ! -s isolated/loader.out
    grep -Fq "$runtime: cannot open shared object file" isolated/loader.err

    mkdir trace
    (
        cd trace
        mkdir data
        printf high > sensor
        printf stop > ./command
        "${trace_runner[@]}" "$application" first > stdout 2> loader.log
        printf '1\n' | cmp - stdout
        printf 'stopped first' | cmp - data/state
        awk -v runtime="$results/$runtime" -v application="$application" \
            -f "$assets/scripts/linux-runtime-trace.awk" loader.log
    )
}

for variant in "${variants[@]}"; do
    target=$variant
    link=$x64
    digest=9d2bd7457a89447c6dc1a4f8bc4c6681b3091b20947071f72f346ad88dd12785
    runner=()
    if [[ $target == linux-arm64 ]]; then
        link=$arm64
        digest=313147a9c3167143bfa02a3caeee556a5c7d1b63a47377e054bc7969b6325087
        runner=("$emulator")
    elif [[ $variant == linux-x64-shared ]]; then
        target=linux-x64
        link=$shared_link
        digest=$shared_pin
        runner=(env -i)
        trace_runner=(env -i LD_DEBUG=libs)
    elif [[ $variant == linux-arm64-shared ]]; then
        target=linux-arm64
        link=$guest_link
        digest=$guest_pin
        runner=(env -i "$emulator" -L "$guest_root")
        trace_runner=("${runner[@]}" -E LD_DEBUG=libs)
    fi
    for profile in debug release; do
        mkdir -p "$proof/$variant/$profile"
        cd "$proof/$variant/$profile"
        build=("$compiler" --target "$target" --profile "$profile" --llc "$llvm/llc"
            --linker "$llvm/ld.lld" --source "$assets/RestrictedService.pipe"
            --entry NativeProof.RestrictedService.App.Run --executable
            --link-sdk "$link" --link-sdk-sha256 "$digest")
        if [[ $variant == *-shared ]]; then
            build+=(--linux-shared-runtime)
        fi
        for missing in filesystem synchronization; do
            allowed=filesystem
            if [[ $missing == filesystem ]]; then
                allowed=synchronization
            fi
            status=0
            "${build[@]}" --target-capabilities "$allowed" --output "$PWD/denied" \
                > "no-$missing.log" 2>&1 || status=$?
            test "$status" = 1
            test ! -e denied
            grep -F "target $target lacks capability $missing required by NativeProof.RestrictedService.App.Run" \
                "no-$missing.log" > /dev/null
        done
        "${build[@]}" --target-capabilities filesystem,synchronization --output "$PWD/service"
        results=$PWD
        sha256sum service > service.sha256
        "$llvm/llvm-readobj" --program-headers --needed-libs service > headers.log
        if [[ $target == linux-arm64 ]]; then
            grep -Fxq 'Arch: aarch64' headers.log
        else
            grep -Fxq 'Arch: x86_64' headers.log
        fi
        if [[ $variant == *-shared ]]; then
            verify_shared_load
        elif grep -Eq 'PT_INTERP|PT_DYNAMIC' headers.log; then
            echo "Expected a standalone static service" >&2
            exit 1
        fi
        bash "$assets/scripts/exercise-linux-service.sh" "$proof" "$variant" "$profile" "$results" "${runner[@]}"
    done
done
