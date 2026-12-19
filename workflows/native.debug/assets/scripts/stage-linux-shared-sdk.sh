#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

strip_runtime=false
native_dependencies=false
while [[ $# -gt 0 ]]; do
    case "$1" in
        --strip-runtime) strip_runtime=true ;;
        --native-dependencies) native_dependencies=true ;;
        *) break ;;
    esac
    shift
done
if [[ $# != 3 ]]; then
    printf '%s\n' 'Usage: stage-linux-shared-sdk.sh [--strip-runtime] [--native-dependencies] INSTALLED_SDK CXX OUTPUT' >&2
    exit 2
fi

installed=$1
cxx=$2
output=$3
if [[ "$installed" != /* || "$cxx" != /* || "$output" != /* || ! -x "$cxx" ]]; then
    printf '%s\n' 'Select an absolute installed SDK, toolchain compiler and fresh output directory.' >&2
    exit 1
fi

runtime=libpipelang_native_app_runtime.so.19
runtime_source="$installed/share/pipelang-model/native-application/$runtime"
sdk_tool="$installed/bin/pipelang-sdk-tool"
test -f "$runtime_source"
test -x "$sdk_tool"
mkdir "$output"
# Clean up only the fresh directory created by this invocation.
trap 'rm -rf -- "$output"' EXIT
install -m 0644 "$runtime_source" "$output/$runtime"
if [[ "$strip_runtime" == true ]]; then
    strip --strip-unneeded -- "$output/$runtime"
fi

inputs=(crt1.o crti.o crtbegin.o crtend.o crtn.o libc.so.6)
if [[ "$native_dependencies" == true ]]; then
    inputs+=(libstdc++.so.6 libgcc_s.so.1 libm.so.6 libc_nonshared.a)
fi
for input in "${inputs[@]}"; do
    resolved=$("$cxx" "-print-file-name=$input")
    if [[ "$resolved" != /* || ! -f "$resolved" ]]; then
        printf 'Linux shared runtime SDK input unavailable: %s\n' "$input" >&2
        exit 1
    fi
    install -m 0644 "$resolved" "$output/$input"
done

"$sdk_tool" manifest --prefix "$output" --manifest "$output/link-sdk.json" \
    --roots "$runtime" "${inputs[@]}"
sha256sum "$output/link-sdk.json" | cut -d ' ' -f 1 > "$output/link-sdk.sha256"
trap - EXIT
