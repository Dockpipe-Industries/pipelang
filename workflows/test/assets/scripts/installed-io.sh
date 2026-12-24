#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

digest() {
    sha256sum < "$1" | cut -d' ' -f1
}

if [[ $# == 0 ]]; then
    sdk="${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?}/sdk"
    provider="${PIPELANG_IO_PROVIDER:?Select the qualified crypto fixture}"
    proof="${PIPELANG_IO_PROOF:?Supply a fresh proof directory}"
    runner="$sdk/bin/pipelang-contained"
    [[ "$proof" == /* && "$proof/" != "$PWD/"* && "$provider" == /* ]]
    mkdir "$proof"
    if ! "$runner" job --output "$proof/job" --estate "$proof" --timeout 900 -- /bin/bash "$0" \
        "$proof" "$sdk" "$provider" "$(digest "$sdk/share/pipelang-model/sdk-manifest.json")" \
        "${PIPELANG_IO_PROVIDER_SUMS_SHA256:?Pin the provider inventory}" "$(digest "$runner")" \
        >"$proof/launcher.log" 2>&1; then
        tail -c 5000 "$proof/job.output"
        exit 1
    fi
    tail -15 "$proof/job.output"
    exit 0
fi

: "${CONTAINED_JOB_SLICE:?Verified job required}"
proof=$1
sdk=$2
provider=$3
core=$4
runner="$sdk/bin/pipelang-contained"
[[ $(digest "$provider/SHA256SUMS") == "$5" && $(digest "$runner") == "$6" ]]
(cd "$provider" && sha256sum --strict --check SHA256SUMS)
case "$(uname -sm)" in
    "Linux x86_64") triple=x86_64-unknown-linux-gnu ;;
    "Linux aarch64") triple=aarch64-unknown-linux-gnu ;;
    *) exit 2 ;;
esac
unit() {
    local name=$1
    shift
    if ! "$runner" unit --output "$proof/$name" --estate "$proof" --timeout 360 -- "$@" \
            >"$proof/$name.log" 2>&1; then
        tail -c 3500 "$proof/$name.output"
        tail -c 750 "$proof/$name.log"
        exit 1
    fi
    echo "$name passed"
}

unit relocate /usr/bin/cp -a "$sdk" "$proof/core"
sdk="$proof/core"
archive=$(digest "$provider/lib/libpipelang_crypto.a")
lock=$(digest "$provider/Cargo.lock")
[[ "$lock" == 537415a296be488edf2a780f1eb05d22dc7b76535b5dcefff231b7b65b63f3e8 ]]
# This CI fixture was built and exercised on this runner. Record the actual
# artifacts before passing them to the unmodified CryptoStream installer.
jq -n --arg target "$triple" --arg archive "$archive" --arg lock "$lock" \
    '{target:$target, artifact_sha256:$archive, lock_sha256:$lock}' > "$proof/provider.json"
cmake=/usr/bin/cmake
unit crypto-configure "$cmake" -S modules/crypto-stream -B "$proof/crypto-build" \
    -DCMAKE_PREFIX_PATH="$sdk" -DCMAKE_INSTALL_PREFIX="$proof/crypto" \
    -DPIPELANG_CORE_MANIFEST_SHA256="$core" -DPIPELANG_CRYPTO_PROVIDER_PREFIX="$provider" \
    -DPIPELANG_CRYPTO_PROVIDER_LIBRARY_SHA256="$archive" -DPIPELANG_CRYPTO_PROVIDER_LOCK_SHA256="$lock" \
    -DPIPELANG_CRYPTO_PROVIDER_HEADER_SHA256="$(digest "$provider/include/pipelang_crypto_stream.h")" \
    -DPIPELANG_CRYPTO_PROVIDER_RECEIPT="$proof/provider.json" \
    -DPIPELANG_CRYPTO_PROVIDER_RECEIPT_SHA256="$(digest "$proof/provider.json")"
unit crypto-install "$cmake" --install "$proof/crypto-build"
mv "$proof/crypto" "$proof/relocated-crypto"
crypto="$proof/relocated-crypto"
crypto_pin=$(digest "$crypto/share/pipelang-crypto-stream/sdk-manifest.json")
pins=(-DPIPELANG_CORE_MANIFEST_SHA256="$core" -DPIPELANG_CRYPTO_STREAM_MANIFEST_SHA256="$crypto_pin")
unit files-configure "$cmake" -S modules/file-streams -B "$proof/files-build" \
    "-DCMAKE_PREFIX_PATH=$sdk;$crypto" -DCMAKE_INSTALL_PREFIX="$proof/files" "${pins[@]}"
unit files-install "$cmake" --install "$proof/files-build"
mv "$proof/files" "$proof/relocated-files"
files="$proof/relocated-files"
file_pin=$(digest "$files/share/pipelang-file-streams/sdk-manifest.json")
pins+=(-DPIPELANG_FILE_STREAMS_MANIFEST_SHA256="$file_pin" "-DCMAKE_PREFIX_PATH=$sdk;$crypto;$files")
source_library() {
    jq -n --arg root "$1" --arg pin "$(digest "$1/library.json")" \
        '{root:$root, descriptor:"library.json", sha256:$pin}'
}
{
    source_library "$crypto/share/pipelang-crypto-stream/library"
    source_library "$files/share/pipelang-file-streams/library"
} | jq -s '{protocol:"pipelang.source-library-references.v1", libraries:.}' > "$proof/references.json"
unit portable-configure "$cmake" -S tests/portable-file-streams -B "$proof/portable" \
    "${pins[@]}" -DPIPELANG_TEST_REFERENCES="$proof/references.json"
unit portable-build "$cmake" --build "$proof/portable" --parallel 1
unit portable-run "$proof/portable/portable-file-streams" "$proof/unicode"
testing="$sdk/share/pipelang-model/libraries/testing"
unit suite-configure "$cmake" -S tests/file-streams -B "$proof/suite" "${pins[@]}" \
    -DPIPELANG_TESTING_LIBRARY_ROOT="$testing" -DPIPELANG_TESTING_LIBRARY_SHA256="$(digest "$testing/library.json")"
unit suite-build "$cmake" --build "$proof/suite" --parallel 1
unit suite-run "$proof/suite/file_streams_source_contracts" "$proof/suite-data"
printf 'Native %s SDK %s CryptoStream %s FileStreams %s\n' "$triple" "$core" "$crypto_pin" "$file_pin"

for mode in OFF ON; do
    workspace="$proof/workspace-$mode"
    unit "workspace-configure-$mode" "$cmake" -S modules/workspace-io -B "$workspace" \
        -DCMAKE_PREFIX_PATH="$sdk" -DPIPELANG_WORKSPACE_SNAPSHOT="$mode" \
        -DPIPELANG_WORKSPACE_CRYPTO_PREFIX="$provider" \
        -DPIPELANG_WORKSPACE_CRYPTO_HEADER_SHA256="$(digest "$provider/include/pipelang_crypto.h")" \
        -DPIPELANG_WORKSPACE_CRYPTO_LIBRARY_SHA256="$archive"
    unit "workspace-build-$mode" "$cmake" --build "$workspace" --parallel 1
    unit "workspace-run-$mode" "$workspace/workspace-io-contract"
done
