#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

revision=$1
producer_run=$2
input=$3
output=$4
x64_digest=$5
arm64_digest=$6
[[ "$revision" =~ ^[0-9a-f]{40}$ && "$producer_run" =~ ^[0-9]+$ ]]
mkdir "$output"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT

stage() {
    local architecture=$1
    local runner=$2
    local digest=$3
    local archive="$input/$runner/native-sdk.tar.gz"
    local prefix="$scratch/$architecture"
    local asset="pipelang-sdk-linux-$architecture.tar.gz"
    [[ "$digest" =~ ^[0-9a-f]{64}$ ]]
    printf '%s  %s\n' "$digest" "$archive" | sha256sum --check --status
    mkdir "$prefix"
    tar -xzf "$archive" -C "$prefix" -- sdk
    test -f "$prefix/sdk/share/pipelang-model/sdk-manifest.json"
    tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -C "$prefix" -cf - sdk |
        gzip -n > "$output/$asset"
    local archive_digest manifest_digest
    archive_digest=$(sha256sum "$output/$asset" | cut -d' ' -f1)
    manifest_digest=$(sha256sum "$prefix/sdk/share/pipelang-model/sdk-manifest.json" | cut -d' ' -f1)
    jq -n --arg platform "linux-$architecture" --arg runner "$runner" --arg asset "$asset" \
        --arg sha256 "$archive_digest" --arg manifest_sha256 "$manifest_digest" \
        '{key: $platform, value: {runner: $runner, asset: $asset, sha256: $sha256, manifest_sha256: $manifest_sha256}}'
}

stage x64 ubuntu-24.04 "$x64_digest" > "$scratch/x64.json"
stage arm64 ubuntu-24.04-arm "$arm64_digest" > "$scratch/arm64.json"
jq -s --arg source_commit "$revision" --arg run_id "$producer_run" \
    '{schema: "pipelang.dev-sdk.v1", source_commit: $source_commit, run_id: $run_id, sdk: from_entries}' \
    "$scratch/x64.json" "$scratch/arm64.json" > "$output/sdk-release.json"
(cd "$output" && sha256sum pipelang-sdk-linux-x64.tar.gz pipelang-sdk-linux-arm64.tar.gz sdk-release.json > SHA256SUMS.txt)
