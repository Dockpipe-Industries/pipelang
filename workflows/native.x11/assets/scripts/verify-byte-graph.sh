#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
llc=$4
project=$(cd "$(dirname "$0")/../byte-graph" && pwd -P)
native="$sdk/share/pipelang-model/native-application"
compiler="$native/pipelang-objectc"
mkdir -p "$work"
for profile in debug release; do
    flags=(-O0 -g)
    if [[ "$profile" == release ]]; then flags=(-O2); fi
    "$compiler" --project-root "$project" --project-entry ByteOwner.pipe \
        --entry ByteGraphProof.ByteOwner.Build --host-symbol proof_byte_owner \
        --host-method Count --host-method LastByte --host-method Clear \
        --target linux-x64 --llc "$llc" --profile "$profile" --output "$work/owner-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread "${flags[@]}" \
        -I"$sdk/include" "$project/TemporaryByteGraphTest.cpp" "$work/owner-$profile.o" \
        "$native/libpipelang_native_app_runtime.a" -ldl -o "$work/run-$profile"
    env -i /usr/bin/timeout 30 "$work/run-$profile"
    printf 'Byte graph hosted ownership passed in %s\n' "$profile"
done
