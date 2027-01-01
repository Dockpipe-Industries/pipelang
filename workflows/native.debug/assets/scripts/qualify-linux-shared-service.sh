#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
stage=${1:?Supply the installed shared SDK}
shared_pin=${2:?Supply the shared SDK manifest digest}
llvm=${3:?Supply the LLVM bin directory}
emulator=${4:?Supply qemu-aarch64-static}
x64=${5:?Supply the x64 static link kit}
arm64=${6:?Supply the ARM64 static link kit}
link=${7:?Supply the x64 shared link kit}
link_pin=${8:?Supply the shared link kit manifest digest}
system=${9:?Supply the pinned glibc image checksums}
proof=${10:?Supply a fresh absolute output directory}
guest_options=()
cases=42
if [[ $# == 13 ]]; then
    guest_link=${11:?Supply the ARM64 shared link kit}
    guest_pin=${12:?Supply its pinned digest}
    guest_root=${13:?Supply the guest runtime sysroot}
    guest_options=("$guest_link" "$guest_pin" "$guest_root")
    cases=56
elif [[ $# != 10 ]]; then
    echo "Supply all three guest inputs together" >&2
    exit 2
fi
scripts=$(cd "$(dirname "$0")" && pwd -P)
runtime=libpipelang_native_app_runtime.so.19
"$stage/bin/pipelang-sdk-tool" verify --prefix "$stage" \
    --manifest "$stage/share/pipelang-model/sdk-manifest.json" --sha256 "$shared_pin"
test "$(<"$link/link-sdk.sha256")" = "$link_pin"
printf '%s  %s\n' "$link_pin" "$link/link-sdk.json" | sha256sum --check --status
cmp "$link/$runtime" "$stage/share/pipelang-model/native-application/$runtime"
mkdir "$proof"
cd "$proof"
cp "$system" system.sha256
sha256sum --check --strict system.sha256 > image.log
bash "$scripts/verify-linux-shared-runtime.sh" "$stage" "$link" "$llvm/llc" "$llvm/ld.lld" \
    "$proof/consumer proof" > check.log 2>&1
bash "$scripts/qualify-linux-service.sh" "$stage" "$shared_pin" "$llvm" "$emulator" \
    "$x64" "$arm64" "$proof/services" "$link" "$link_pin" "${guest_options[@]}" > services.log
test "$(wc -l < services.log)" = "$cases"
if [[ ${#guest_options[@]} != 0 ]]; then
    bash "$scripts/verify-arm64-shared-consumer.sh" "$stage" "$llvm" "$emulator" \
        "${guest_options[@]}" "$proof/services" "$proof/arm-check"
fi
check="$scripts/check-linux-loaded-libraries.sh"
for profile in debug release; do
    bundle="$proof/consumer proof"
    service="$proof/services/linux-x64-shared/$profile"
    bash "$check" "$proof/system.sha256" "$stage/share/pipelang-model/native-application/$runtime" \
        "$bundle/relocated/app-$profile" "$bundle/$profile.loader" "$proof/consumer-$profile"
    bash "$check" "$proof/system.sha256" "$stage/share/pipelang-model/native-application/$runtime" \
        "$service/service" "$service/trace/loader.log" "$proof/service-$profile"
done
mkdir controls
cd controls
cp "$proof/system.sha256" clean
cp "$service/trace/loader.log" trace
sed '/calling init: .*libm.so.6/d' trace > missing
sed '/calling init: .*libm.so.6/p' trace > duplicate
sed '/calling init: .*libm.so.6/s@/lib/@/unexpected/@' trace > foreign
sed '/calling init: .*libm.so.6/s/^[[:space:]]*[0-9]*:/999999:/' trace > unrelated
sed '1{s/^[^0]/0/;t;s/^0/1/;}' clean > drift
for control in missing duplicate foreign unrelated drift; do
    input=$control
    list=clean
    if [[ $control == drift ]]; then
        input=trace
        list=drift
    fi
    if bash "$check" "$list" "$link/$runtime" "$service/service" "$input" "check-$control" > "$control.log" 2>&1; then
        echo "Unexpected pass $control"
        exit 1
    fi
    case "$control" in
        drift) grep -Fq FAILED check-drift/system.log ;;
        unrelated) grep -Fq "spans processes" "$control.log" ;;
        *) grep -Fq "differ" "$control.log" ;;
    esac
    echo "Rejected $control"
done
