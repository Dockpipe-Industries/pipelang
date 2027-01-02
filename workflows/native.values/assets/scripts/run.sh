#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
build=${PIPELANG_VALUES_BUILD:?Set PIPELANG_VALUES_BUILD to a configured model build}
sdk=${PIPELANG_VALUES_SDK:?Set PIPELANG_VALUES_SDK to the relocated SDK}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cmake --build "$build" --target pipelang-sdk-tool-tests --parallel 2
"$build/sdk-tools/pipelang-sdk-tool-tests" --native-value-contracts
"$sdk/share/pipelang-model/native-application/pipelang-objectc" \
    --source tests/native-values/Probe.pipe --entry Test.NativeValues.Probe.Run \
    --target linux-x64 --c-interop-emit-cxx --c-interop-symbol probe_values \
    --profile release --output "$out/generated.cpp"
c++ -std=c++20 -DPIPELANG_C_INTEROP_ULONG_OWNER -I"$sdk/include" \
    -Isrc/native/third_party "$out/generated.cpp" tests/native-values/Probe.cpp -o "$out/probe"
"$out/probe"
