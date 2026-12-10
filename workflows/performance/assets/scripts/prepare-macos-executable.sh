#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the restored native SDK proof}"
: "${RUNNER_TEMP:?Select the hosted runner scratch directory}"
: "${GITHUB_ENV:?Select the hosted environment file}"

sdk="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk"
runtime="$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a"
link_sdk="$RUNNER_TEMP/compiler-performance-link-sdk"
llvm_bin="$(brew --prefix llvm@20)/bin"
llc="$llvm_bin/llc"
dsymutil="$llvm_bin/dsymutil"
test -x "$llc"
test -x "$dsymutil"

linker=$(xcrun --sdk macosx --find ld)
sysroot=$(xcrun --sdk macosx --show-sdk-path)
sdk_version=$(xcrun --sdk macosx --show-sdk-version)
bash workflows/native.debug/assets/scripts/stage-macos-link-sdk.sh "$runtime" "$sdk/bin/pipelang-sdk-tool" "$link_sdk"

{
    printf 'PIPELANG_COMPILER_BENCHMARK_LLC=%s\n' "$llc"
    printf 'PIPELANG_COMPILER_BENCHMARK_LINKER=%s\n' "$linker"
    printf 'PIPELANG_COMPILER_BENCHMARK_LINK_SDK=%s\n' "$link_sdk"
    printf 'PIPELANG_COMPILER_BENCHMARK_LINK_SDK_SHA256=%s\n' "$(cat "$link_sdk/link-sdk.sha256")"
    printf 'PIPELANG_COMPILER_BENCHMARK_MACOS_SYSROOT=%s\n' "$sysroot"
    printf 'PIPELANG_COMPILER_BENCHMARK_MACOS_SDK_VERSION=%s\n' "$sdk_version"
    printf 'PIPELANG_COMPILER_BENCHMARK_MACOS_DEPLOYMENT_TARGET=26.0\n'
    printf 'PIPELANG_COMPILER_BENCHMARK_DSYMUTIL=%s\n' "$dsymutil"
} >> "$GITHUB_ENV"
