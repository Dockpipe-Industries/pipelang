#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

cd "$1"
platforms=(linux-{x64,arm64} macos-arm64 windows-{x64,arm64})
case "$4" in
    dev) ;;
    full) platforms+=(macos-x64) ;;
    *) exit 2 ;;
esac
jq -e --arg revision "$2" --arg run "$3" --args '
    .schema == "pipelang.dev-sdk.v1" and .source_commit == $revision and .run_id == $run and
    (.sdk | keys) == ($ARGS.positional | sort) and
    all(.sdk | to_entries[];
        .value.asset == ("pipelang-sdk-" + .key + ".tar.gz") and
        (.value.producer_sha256 | test("^[a-f0-9]{64}$")) and
        (.value.manifest_sha256 | test("^[a-f0-9]{64}$")))
' "${platforms[@]}" < sdk-release.json > /dev/null

# Regenerate the entire inventory. A subset can pass sha256sum --check.
archives=(pipelang-sdk-*.tar.gz)
[[ ${#archives[@]} -eq ${#platforms[@]} ]]
sha256sum "${archives[@]}" sdk-release.json | cmp - SHA256SUMS.txt
for platform in "${platforms[@]}"; do
    archive="pipelang-sdk-$platform.tar.gz"
    digest=$(sha256sum "$archive" | cut -d' ' -f1)
    manifest=$(tar -xOzf "$archive" sdk/share/pipelang-model/sdk-manifest.json | sha256sum | cut -d' ' -f1)
    jq -e --arg platform "$platform" --arg digest "$digest" --arg manifest "$manifest" '
        .sdk[$platform] | .sha256 == $digest and .manifest_sha256 == $manifest
    ' sdk-release.json > /dev/null
done
