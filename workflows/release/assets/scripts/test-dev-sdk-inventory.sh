#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

verify="$PWD/workflows/release/assets/scripts/verify-dev-sdk.sh"
mkdir -p "$1/sdk/share/pipelang-model"
cd "$1"

manifest=sdk/share/pipelang-model/sdk-manifest.json
for platform in linux-{x64,arm64} macos-arm64 windows-{x64,arm64} macos-x64; do
    asset="pipelang-sdk-$platform.tar.gz"
    printf '%s\n' "$platform" > "$manifest"
    tar -czf "$asset" sdk
    jq -n --arg platform "$platform" --arg asset "$asset" \
        --arg digest "$(sha256sum "$asset" | cut -d' ' -f1)" \
        --arg manifest "$(sha256sum "$manifest" | cut -d' ' -f1)" \
        '{key: $platform, value: {asset: $asset, sha256: $digest,
            producer_sha256: $digest, manifest_sha256: $manifest}}' >> entries
done
jq -s '{schema: "pipelang.dev-sdk.v1", source_commit: "fixture", run_id: "1", sdk: from_entries}' entries > complete
cp complete sdk-release.json

matrix=full

check_inventory() {
    sha256sum pipelang-sdk-*.tar.gz sdk-release.json > SHA256SUMS.txt
    bash "$verify" . fixture 1 "$matrix"
}

check_inventory
if bash "$verify" . fixture 1 dev; then
    echo "Accepted Intel in the dev inventory" >&2
    exit 1
fi

matrix=dev
mv pipelang-sdk-macos-x64.tar.gz intel.tar.gz
jq 'del(.sdk["macos-x64"])' sdk-release.json > complete
cp complete sdk-release.json
check_inventory
if bash "$verify" . fixture 1 full; then
    echo "Accepted a promotion without Intel" >&2
    exit 1
fi

for change in 'del(.sdk["macos-arm64"])' '.sdk["windows-arm64"].manifest_sha256 = .sdk["windows-x64"].manifest_sha256'; do
    jq "$change" complete > sdk-release.json
    if check_inventory; then
        echo "Accepted invalid release metadata: $change" >&2
        exit 1
    fi
done

cp complete sdk-release.json
cp pipelang-sdk-macos-arm64.tar.gz pipelang-sdk-extra.tar.gz
if check_inventory; then
    echo 'Accepted an extra archive in the checksum inventory' >&2
    exit 1
fi
mv pipelang-sdk-extra.tar.gz rejected-extra.tar.gz
check_inventory
sed -i '/pipelang-sdk-macos-arm64.tar.gz/d' SHA256SUMS.txt
if bash "$verify" . fixture 1 "$matrix" > /dev/null; then
    echo 'Accepted an incomplete checksum inventory' >&2
    exit 1
fi

printf x >> pipelang-sdk-macos-arm64.tar.gz
if check_inventory 2>/dev/null; then
    echo 'Accepted a modified ARM64 archive' >&2
    exit 1
fi
