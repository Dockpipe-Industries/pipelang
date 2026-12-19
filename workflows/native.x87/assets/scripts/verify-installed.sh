#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
llc=$2
proof=$3
assets=$(cd "$(dirname "$0")/.." && pwd -P)
native="$sdk/share/pipelang-model/native-application"
mkdir "$proof"
sha256sum "$sdk/bin/pipelang-modelc" "$native/pipelang-objectc" \
    "$native/libpipelang_native_app_runtime.a" "$llc" \
    "$assets/ExtendedObservation.pipe" > "$proof/inputs.sha256"
/bin/bash "$assets/scripts/verify.sh" "$sdk/bin/pipelang-modelc" "$proof/reference" "$sdk/include"
for profile in debug release; do
    flags=(-O0 -g)
    if [[ "$profile" == release ]]; then
        flags=(-O2)
    fi
    "$native/pipelang-objectc" --source "$assets/ExtendedObservation.pipe" \
        --entry NativeProof.ExtendedObservation.Session.Observe \
        --host-symbol proof_extended_observation --target linux-x64 \
        --profile "$profile" --llc "$llc" --output "$proof/$profile.o"
    /usr/bin/c++ -std=c++20 "${flags[@]}" -pthread -fPIE -pie \
        -Wall -Wextra -Wpedantic -Werror -frounding-math -fno-fast-math -ffp-contract=off \
        -I "$sdk/include" "$assets/TemporaryNativeExtendedObservation.cpp" \
        "$proof/$profile.o" "$native/libpipelang_native_app_runtime.a" -ldl \
        -o "$proof/$profile"
    env -i /usr/bin/timeout 20 "$proof/$profile"
done
for effect in pure async; do
    jq -r '.modules[0].source' "$proof/reference/$effect.json" > "$proof/$effect.pipe"
    if "$native/pipelang-objectc" --source "$proof/$effect.pipe" \
        --entry NativeProof.ExtendedObservation.Session.Observe \
        --host-symbol proof_extended_refused --target linux-x64 \
        --profile debug --llc "$llc" --output "$proof/$effect.o" \
        > "$proof/$effect.refusal.log" 2>&1; then
        printf 'Native object compiler accepted %s environment observation\n' "$effect" >&2
        exit 1
    fi
    rg -Fq 'synchronous nonparallel effect' "$proof/$effect.refusal.log"
    test ! -e "$proof/$effect.o"
done
