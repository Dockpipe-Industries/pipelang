#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
proof=${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?select an installed toolchain}
work=${PIPELANG_DAP_PROOF:?select a fresh proof directory}
adapter=${PIPELANG_DAP_ADAPTER:?select lldb-dap}
digest=${PIPELANG_SDK_SHA256:?select the expected SDK manifest digest}
[[ $work == /* && $proof == /* && $adapter == /* && -x $adapter ]]
[[ $(uname -sm) == 'Linux x86_64' ]]
mkdir -m 700 "$work"

sdk="$proof/sdk"
runner="$proof/build/containedexec/pipelang-contained"
runtime="$sdk/share/pipelang-model/native-application"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
assets="$PWD/workflows/native.debug/assets"
llc=$(command -v llc)
node=$(command -v node)
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$digest"

cp -R "$assets/profile" "$work/original"
"$runner" job --output "$work/compile" --estate "$work" --timeout 90 -- "$runtime/pipelang-objectc" \
    --profile debug --target host --llc "$llc" --runtime --project-root "$work/original" \
    --project-entry Entry.pipe --entry NativeProfile.Entry.Run --output "$work/standalone.o"
"$runner" job --output "$work/link" --estate "$work" --timeout 90 -- /usr/bin/c++ -no-pie \
    "$work/standalone.o" "$runtime/libpipelang_native_app_runtime.a" -pthread -o "$work/standalone"

mv "$work/original" "$work/moved sources"
"$runner" job --output "$work/debug" --estate "$work" --timeout 60 -- \
    "$node" "$assets/scripts/debug-session.mjs" "$work" "$adapter" "$digest"
