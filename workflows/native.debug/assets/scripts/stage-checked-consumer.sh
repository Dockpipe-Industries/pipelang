#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
assets=$(cd "$(dirname "$0")/.." && pwd -P)
fixture="$assets/telemetry-package"
sdk=${1:?Supply the installed SDK}
proof=${2:?Supply a new absolute directory}
mkdir "$proof"
cd "$proof"
mkdir -p project/{src,cache/local/blobs}
cp "$assets/CheckedConsumer.pipe" project/src/
jq -c . "$fixture/monitor.lock.json" > project/pipelang.lock.json
jq -c --slurpfile lock project/pipelang.lock.json '
    .dependencies = $lock[0].dependencies
    | .publishers = [$lock[0].packages[] | {name, publisher}]
' "$fixture/pipelang.json" > project/pipelang.json
while read -r file hash; do
    source="$fixture/$file"
    if [[ $file == TelemetryAlarm.pipe ]]; then
        source="$assets/$file"
    fi
    printf '%s  %s\n' "$hash" "$source" | sha256sum --check --status
    cp "$source" "project/cache/local/blobs/$hash"
done < <(jq -r '.packages[].sources[] | [.path, .sha256] | @tsv' project/pipelang.lock.json)

# Keep the v1 sidecar and v2 publisher inputs separate. Both use the same
# consumer, monitor, alarm and recorder sources.
cp -r project publisher
jq '.protocol = "pipelang.packages.v2" | .sdk_imports = {libraries: []}' \
    project/pipelang.json > publisher/pipelang.json
while read -r name descriptor; do
    jq -c --arg name "$name" --arg descriptor "$descriptor" --slurpfile effects "$fixture/monitor.effects.json" '
        .protocol = "pipelang.release-metadata.v2"
        | .package.name = $name
        | .readme_text = ("# " + $name + "\n\nOffline qualification fixture.\n")
        | .sdk_imports = {libraries: []}
        | .effects_text = ({operations: [
            $effects[0].operations[] | select(.descriptor_sha256 == $descriptor)
            | del(.descriptor_sha256) | .source |= split("/")[-1]
        ]} | tojson)
    ' "$fixture/metadata.json" > metadata.json
    hash=$(sha256sum < metadata.json | cut -c1-64)
    mv metadata.json "publisher/cache/local/blobs/$hash"
    jq -c --arg name "$name" --arg hash "$hash" '
        (.packages[] | select(.name == $name)).metadata_sha256 = $hash
    ' publisher/pipelang.lock.json > updated.json
    mv updated.json publisher/pipelang.lock.json
done < <(jq -r '.packages[] | [.name,.descriptor_sha256] | @tsv' project/pipelang.lock.json)

for graph in project publisher; do
    (
        cd "$graph"
        sha256sum pipelang.json pipelang.lock.json src/*.pipe > inputs.sha256
        "$sdk/bin/pipelang" package bind-host
        "$sdk/bin/pipelang" package install --offline --cache "$PWD/cache"
        printf 'downloads=0\nbytes=0\n' | cmp - .pipelang/install.receipt
        sha256sum --check --status inputs.sha256
    )
done
jq '.operations |= map(select(.method | endswith("Alarm.Next") | not))' \
    "$fixture/monitor.effects.json" > missing.json
jq '(.operations[] | select(.method | endswith("Alarm.Next"))).requires = ["filesystem"]' \
    "$fixture/monitor.effects.json" > excess.json
