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
runtime="$model/cross/linux-rv64gc-hosted"
archive="$runtime/libpipelang_native_app_runtime.a"
library=libpipelang_native_app_runtime.so.19
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$model/sdk-manifest.json" --sha256 "$pin"
mkdir "$proof"
cd "$proof"
target=linux-rv64gc-hosted
guest="$cross/usr/riscv64-linux-gnu"
cxx=("$cross/usr/bin/riscv64-linux-gnu-g++-13" --sysroot="$cross" -march=rv64gc -mabi=lp64d -pthread)
flags=(-std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -I"$sdk/include")
runner=(env -i "$emulator" -L "$guest")
"$compiler" --target "$target" --describe-target --target-capabilities filesystem,synchronization > target.json
jq -e '.runtime.profile == "hosted" and .machine.abi == "lp64d" and .machine.pointer_bits == 64' target.json
digest=$(sha256sum < target.json | cut -d' ' -f1)
reject() {
    local name=$1 diagnostic=$2 status=0
    shift 2
    "$compiler" --target "$target" "$@" > "$name.log" 2>&1 || status=$?
    test "$status" = 1
    grep -Fq -- "$diagnostic" "$name.log"
    test ! -e denied.o
}

service=(--source "$assets/RestrictedService.pipe" --entry NativeProof.RestrictedService.App.Run
    --llc "$llvm/llc" --output "$proof/denied.o")
reject default 'lacks capability filesystem' "${service[@]}" --runtime
reject no-files 'lacks capability filesystem' "${service[@]}" --runtime --target-capabilities synchronization
reject no-sync 'lacks capability synchronization' "${service[@]}" --runtime --target-capabilities filesystem
reject executable '--link-sdk and --linker must be absolute paths' "${service[@]}" --executable
for capability in host network native process; do
    "$compiler" --target "$target" --describe-target --target-capabilities "$capability" > "$capability.json"
    jq -e --arg service "$capability" '.runtime.allowed_capabilities == [$service]' "$capability.json"
    reject "$capability" 'lacks capability filesystem' "${service[@]}" --runtime --target-capabilities "$capability"
done
for attribute in abi pointer_bits isa; do
    case "$attribute" in
        abi) change='.machine.abi="lp64f"' ;;
        pointer_bits) change='.machine.pointer_bits=32' ;;
        isa) change='.machine.isa="rv64imac"' ;;
    esac
    jq "$change" target.json > "$attribute.json"
    changed=$(sha256sum < "$attribute.json" | cut -d' ' -f1)
    reject "$attribute" 'target description does not match' "${service[@]}" --runtime \
        --target-description "$proof/$attribute.json" --target-description-sha256 "$changed"
done
bash "$assets/scripts/verify-riscv64-object.sh" "$compiler" "$llvm/llc" \
    "$assets/../../../examples/native/Select.pipe" "$proof/scalar" "$llvm/ld.lld" "$emulator" > scalar.log
(cd "$guest" && sed 's|  /|  ./|' "$assets/rv64-linux-guest.sha256" | sha256sum --check --strict) > guest.log
sha256sum "$compiler" "$archive" "$runtime/$library" "${cxx[0]}" "$emulator" "$llvm/llc" \
    "$assets/"{Rv64LinuxThreads.cpp,rv64-linux-mixed.s,telemetry-samples.s,SharedAtomics.cpp,SharedAtomics.pipe,RestrictedService.pipe} > inputs.sha256
hosted=("$compiler" --target "$target" --llc "$llvm/llc" --target-description "$proof/target.json"
    --target-description-sha256 "$digest")
"${cxx[@]}" "${flags[@]}" -c "$assets/SharedAtomics.cpp" -o atomic-driver.o
"${cxx[@]}" "${flags[@]}" -c "$assets/Rv64LinuxThreads.cpp" -o thread-driver.o
"${cxx[@]}" -c "$assets/rv64-linux-mixed.s" -o mixed.o
"${cxx[@]}" -c "$assets/telemetry-samples.s" -o samples.o
sed 's/0, 79, 80,/0, 79, 79,/' "$assets/telemetry-samples.s" > changed.s
"${cxx[@]}" -c changed.s -o changed.o
for profile in debug release; do
    mkdir "$proof/$profile"
    cd "$proof/$profile"
    scalar=("$compiler" --target linux-rv64gc --llc "$llvm/llc" --profile "$profile")
    "${scalar[@]}" --source "$assets/Legacy.pipe" --entry Legacy.Legacy.Echo --output "$PWD/echo.o"
    "${scalar[@]}" --source "$assets/TelemetryAlarm.pipe" --entry NativeProof.TelemetryAlarm.Alarm.Next --output "$PWD/alarm.o"
    for input in samples changed; do
        "${cxx[@]}" -static ../thread-driver.o ../mixed.o "../$input.o" echo.o alarm.o -o "$input"
        status=0
        timeout 15 "${runner[@]}" "./$input" > "$input.log" || status=$?
        if [[ $input == samples ]]; then
            test "$status" = 0
            grep -Fx '3072 ordered handoffs, 6144 atomic increments' samples.log
        else
            test "$status" = 13
        fi
    done
    "${hosted[@]}" --profile "$profile" --source "$assets/SharedAtomics.pipe" \
        --entry NativeProof.SharedAtomics.Session.Run --host-symbol proof_shared_atomics --output "$PWD/atomic.o"
    "${cxx[@]}" -static ../atomic-driver.o atomic.o "$archive" -o atomic
    timeout 20 "${runner[@]}" ./atomic | tee atomic.log
    "${hosted[@]}" --profile "$profile" --source "$assets/RestrictedService.pipe" \
        --entry NativeProof.RestrictedService.App.Run --runtime --output "$PWD/service.o"
    mkdir static shared
    "${cxx[@]}" -static service.o "$archive" -o static/service
    cp "$runtime/$library" shared/
    "${cxx[@]}" -no-pie service.o "shared/$library" -Wl,-rpath,'$ORIGIN' -o shared/service
    for object in atomic.o service.o echo.o alarm.o; do
        "$llvm/llvm-readobj" --file-headers --arch-specific "$object" > "$object.headers"
        grep -Fq EF_RISCV_FLOAT_ABI_DOUBLE "$object.headers"
        grep -Fq EF_RISCV_RVC "$object.headers"
        grep -Fq 'rv64i2p1_m2p0_a2p1_f2p2_d2p2_c2p0_zicsr2p0_zifencei2p0' "$object.headers"
    done
    mkdir trace
    (
        cd trace
        mkdir data
        printf high > sensor
        printf stop > ./command
        "${runner[@]}" -E LD_DEBUG=libs "$proof/$profile/shared/service" first > result 2> loader.log
        printf '1\n' | cmp - result
        printf 'stopped first' | cmp - data/state
        bash "$assets/scripts/check-linux-loaded-libraries.sh" "$assets/rv64-linux-guest.sha256" \
            "$runtime/$library" "$proof/$profile/shared/service" "$PWD/loader.log" "$PWD/loaded" "$guest"
    )
    sha256sum *.o samples changed atomic static/service shared/service > images.sha256
    for mode in static shared; do
        bash "$assets/scripts/exercise-linux-service.sh" "$proof" "$target-$mode" "$profile" "$PWD/$mode" "${runner[@]}"
    done
done
test "$(wc -l < "$proof/runs.log")" = 28
sha256sum --check --status "$proof/inputs.sha256"
bash "$assets/scripts/qualify-rv64-link.sh" "$sdk" "$pin" "$cross" "$llvm" "$emulator" "$proof/direct"
