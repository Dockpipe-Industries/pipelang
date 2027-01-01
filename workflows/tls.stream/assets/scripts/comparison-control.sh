#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Use the exact admitted TLS provider. The observer renames only the call
# from the test adapter so Mach-O and COFF do not need GNU ld --wrap.
set -euo pipefail
sdk=$1
proof=$2
target=$3
expected=$4
source workflows/tls.stream/assets/scripts/binding-tools.sh
binding_tools "$target"

build="$proof/tls-build"
crypto="$proof/provider/libcrypto.a"
verify_archive() {
    [[ -f "$crypto" && ! -L "$crypto" ]]
    [[ $(sha256sum < "$crypto" | cut -d' ' -f1) == "$expected" ]]
}
verify_archive
flags=(-std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror "-I$sdk/include" "-I$build/include")
libraries=("$crypto")
suffix=
case "$target" in
    linux-*) libraries+=(-ldl -pthread) ;;
    windows-*)
        suffix=.exe
        libraries+=(-static -lws2_32 -lcrypt32 -ladvapi32 -luser32 -lbcrypt)
        ;;
esac
"$cxx" "${flags[@]}" -DCRYPTO_memcmp=observe_comparison \
    -c modules/crypto-stream/native-binding/DigestComparison.cpp -o "$build/observed-comparison.o"
"$cxx" "${flags[@]}" -DPIPELANG_OBSERVE_COMPARISON tests/crypto-comparison/ProviderCancellation.cpp \
    "$build/observed-comparison.o" "${libraries[@]}" -o "$build/comparison-control$suffix"
verify_archive
sha256sum "$crypto" "$build/comparison-control$suffix"

# Compile the production binding again without the observer. Only this
# archive is visible to the installed PipeLang consumer.
"$cxx" "${flags[@]}" -c modules/crypto-stream/native-binding/DigestComparison.cpp -o "$build/comparison.o"
"$archiver" rcs "$proof/provider/libcomparison.a" "$build/comparison.o"
binding=$(sha256sum < "$proof/provider/libcomparison.a" | cut -d' ' -f1)
jq -n --arg target "$target" --arg binding "$binding" --arg crypto "$expected" '{
    abi: "pipelang.native-dependency.v1",
    target: $target,
    operation_capabilities: [{operation: "digest_equal_256", requires: []}],
    archives: [
        {path: "libcomparison.a", sha256: $binding, operations: ["digest_equal_256"]},
        {path: "libcrypto.a", sha256: $crypto, operations: []}
    ]
}' > "$proof/provider/comparison.json"
