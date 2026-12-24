#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

revision=$1
producer_run=$2
input=$3
output=$4
[[ "$revision" =~ ^[0-9a-f]{40}$ && "$producer_run" =~ ^[0-9]+$ ]]
mkdir "$output"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT

# Check the installed compiler itself before assigning a platform label.
verify_compiler() {
    local platform=$1
    local binary="$2/sdk/bin/pipelang-modelc"
    if [[ "$platform" == windows-* ]]; then
        binary+=.exe
    fi
    local format
    format=$(LC_ALL=C file -b "$binary")
    case "$platform:$format" in
        linux-x64:ELF*64-bit*x86-64*|linux-arm64:ELF*64-bit*aarch64*) return ;;
        macos-x64:Mach-O*64-bit*x86_64*|macos-arm64:Mach-O*64-bit*arm64*) return ;;
        windows-x64:PE32+*x86-64*|windows-arm64:PE32+*Aarch64*|windows-arm64:PE32+*ARM64*) return ;;
    esac
    echo "Unexpected compiler for $platform: $format" >&2
    return 1
}

stage() {
    local platform=$1
    local runner=$2
    local digest=$3
    local archive="$input/$runner/native-sdk.tar.gz"
    local prefix="$scratch/$platform"
    local asset="pipelang-sdk-$platform.tar.gz"
    [[ "$digest" =~ ^[0-9a-f]{64}$ ]]
    printf '%s  %s\n' "$digest" "$archive" | sha256sum --check --status
    mkdir "$prefix"
    tar -xzf "$archive" -C "$prefix" -- sdk
    test -f "$prefix/sdk/share/pipelang-model/sdk-manifest.json"
    verify_compiler "$platform" "$prefix"
    local runtime="$prefix/sdk/share/pipelang-model/native-application"
    local suffix=""
    if [[ "$platform" == windows-* ]]; then
        suffix=.exe
    fi
    test -s "$runtime/pipelang-objectc$suffix"
    test -s "$runtime/pipelang-packages$suffix"
    test -s "$runtime/platform.json"
    test -s "$runtime/crypto/receipt.json"
    test -s "$runtime/crypto.json"
    test -s "$runtime/libpipelang_sdk_crypto.a"
    tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -C "$prefix" -cf - sdk |
        gzip -n > "$output/$asset"
    # The package job ran the relocated consumer against this exact producer.
    # Check that removing the test tools and normalizing timestamps preserved the SDK.
    mkdir "$prefix/consumer"
    tar -xzf "$output/$asset" -C "$prefix/consumer"
    diff --recursive --no-dereference "$prefix/sdk" "$prefix/consumer/sdk"

    local archive_digest manifest_digest
    archive_digest=$(sha256sum "$output/$asset" | cut -d' ' -f1)
    manifest_digest=$(sha256sum "$prefix/sdk/share/pipelang-model/sdk-manifest.json" | cut -d' ' -f1)
    local requirements='{}'
    if [[ "$platform" == linux-* ]]; then
        local versions="$scratch/$platform.versions"
        readelf --version-info "$prefix"/sdk/bin/* \
            "$prefix/sdk/share/pipelang-model/native-application/pipelang-objectc" |
            grep -oE '(GLIBC|GLIBCXX|CXXABI)_[0-9.]+' | sort -Vu > "$versions"
        requirements=$(jq -Rn '
            [inputs | split("_") | {key: .[0], value: .[1]}] | from_entries |
            {minimum_glibc: .GLIBC, minimum_glibcxx: .GLIBCXX, minimum_cxxabi: .CXXABI} |
            with_entries(select(.value != null))' < "$versions")
        jq -e '.minimum_glibc' <<< "$requirements" >/dev/null
    fi
    jq -n --argjson requirements "$requirements" --arg platform "$platform" --arg runner "$runner" --arg asset "$asset" \
        --arg producer_sha256 "$digest" --arg sha256 "$archive_digest" --arg manifest_sha256 "$manifest_digest" \
        '{key: $platform, value: ({runner: $runner, producer_sha256: $producer_sha256, asset: $asset, sha256: $sha256, manifest_sha256: $manifest_sha256}
            + $requirements)}'
}

stage linux-x64 ubuntu-24.04 "$LINUX_X64_SHA256" > "$scratch/linux-x64.json"
stage linux-arm64 ubuntu-24.04-arm "$LINUX_ARM64_SHA256" > "$scratch/linux-arm64.json"
if [[ "$SDK_MATRIX" == full ]]; then
    stage macos-x64 macos-26-intel "$MACOS_X64_SHA256" > "$scratch/macos-x64.json"
fi
stage macos-arm64 macos-26 "$MACOS_ARM64_SHA256" > "$scratch/macos-arm64.json"
stage windows-x64 windows-2022 "$WINDOWS_X64_SHA256" > "$scratch/windows-x64.json"
stage windows-arm64 windows-11-arm "$WINDOWS_ARM64_SHA256" > "$scratch/windows-arm64.json"
jq -s --arg source_commit "$revision" --arg run_id "$producer_run" \
    '{schema: "pipelang.dev-sdk.v1", source_commit: $source_commit, run_id: $run_id, sdk: from_entries}' \
    "$scratch"/*.json > "$output/sdk-release.json"
(cd "$output" && sha256sum pipelang-sdk-*.tar.gz sdk-release.json > SHA256SUMS.txt)

bash "$(dirname "$0")/verify-dev-sdk.sh" "$output" "$revision" "$producer_run" "$SDK_MATRIX"
