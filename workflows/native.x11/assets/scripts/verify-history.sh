#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
work=$3
llc=$4
project=$(cd "$(dirname "$0")/../history" && pwd -P)
native="$sdk/share/pipelang-model/native-application"
mkdir -p "$work"
for profile in debug release; do
    flags=(-O0 -g)
    if [[ $profile == release ]]; then
        flags=(-O2)
    fi
    "$native/pipelang-objectc" --project-root "$project" --project-entry Recorder.pipe \
        --entry Meter.History.Recorder.Fill --host-symbol recorder --host-method Extend --host-method Read \
        --target linux-x64 --llc "$llc" --profile "$profile" --output "$work/receiver-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread "${flags[@]}" \
        -I"$sdk/include" "$project/TemporaryRecorder.cpp" "$work/receiver-$profile.o" \
        "$native/libpipelang_native_app_runtime.a" -ldl -o "$work/run-$profile"
    env -i /usr/bin/timeout 15 "$work/run-$profile"
done
