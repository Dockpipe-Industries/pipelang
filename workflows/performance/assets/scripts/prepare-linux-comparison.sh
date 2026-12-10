#!/bin/sh
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -eu

: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the restored native SDK proof}"
: "${RUNNER_TEMP:?Select the hosted runner scratch directory}"
: "${GITHUB_ENV:?Select the hosted environment file}"

sdk="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk"
native="$sdk/share/pipelang-model/native-application"
inputs="$RUNNER_TEMP/compiler-performance-link-sdk"
compiler_record="$RUNNER_TEMP/compiler-performance-cxx.path"

compare_go=false
if [ "$#" -ne 0 ]; then
    if [ "$#" -ne 1 ] || [ "$1" != --compare-go ]; then
        printf '%s\n' 'Usage: prepare-linux-comparison.sh [--compare-go]' >&2
        exit 2
    fi
    compare_go=true
fi

# Locate host CRT and library inputs even for a native-only measurement.
sdk_cxx=$(command -v g++ || command -v c++ || command -v clang++ || true)
if [ -z "$sdk_cxx" ]; then
    printf '%s\n' 'Linux native SDK staging requires a C++ driver to locate host runtime inputs.' >&2
    exit 1
fi

go_compiler=
rust_compiler=
cpp_compiler=
if [ "$compare_go" = true ]; then
    if ! go_compiler=$(command -v go); then
        printf '%s\n' 'The selected Go comparison requires go on PATH.' >&2
        exit 1
    fi
    rust_compiler=$(rustup which rustc 2>/dev/null || command -v rustc || true)
    cpp_compiler=$sdk_cxx
fi

llvm_compiler=$(command -v llc-18)
if [ "${PIPELANG_SHARED_RUNTIME_COMPARISON:-false}" = true ]; then
    linker=$(command -v mold)
    bash workflows/native.debug/assets/scripts/stage-linux-shared-sdk.sh --strip-runtime "$sdk" "$sdk_cxx" "$inputs"
    printf 'PIPELANG_COMPILER_BENCHMARK_LINUX_SHARED_RUNTIME=ON\n' >> "$GITHUB_ENV"
else
    linker=$(command -v ld)
    printf '%s\n' "$sdk_cxx" > "$compiler_record"
    bash workflows/native.debug/assets/scripts/stage-runtime-sdk.sh \
        "$native/pipelang-objectc" "$native/libpipelang_native_app_runtime.a" \
        "$inputs" "$compiler_record" "$sdk/bin/pipelang-sdk-tool"
fi

{
    printf 'PIPELANG_COMPILER_BENCHMARK_LLC=%s\n' "$llvm_compiler"
    printf 'PIPELANG_COMPILER_BENCHMARK_LINKER=%s\n' "$linker"
    printf 'PIPELANG_COMPILER_BENCHMARK_LINK_SDK=%s\n' "$inputs"
    printf 'PIPELANG_COMPILER_BENCHMARK_LINK_SDK_SHA256=%s\n' "$(cat "$inputs/link-sdk.sha256")"
    for language in GO RUSTC CXX; do
        case "$language" in
            GO) executable="$go_compiler" ;;
            RUSTC) executable="$rust_compiler" ;;
            CXX) executable="$cpp_compiler" ;;
        esac
        if [ -z "$executable" ]; then
            continue
        fi
        checksum=$(sha256sum "$executable")
        printf 'PIPELANG_COMPILER_BENCHMARK_%s=%s\n' "$language" "$executable"
        printf 'PIPELANG_COMPILER_BENCHMARK_%s_SHA256=%s\n' "$language" "${checksum%% *}"
    done
} >> "$GITHUB_ENV"
