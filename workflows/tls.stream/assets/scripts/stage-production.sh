#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Build a locked application against the production manifest, without the
# additional operations used by the two-process peer witnesses.
set -euo pipefail
source workflows/tls.stream/assets/scripts/binding-tools.sh
sdk=$1
proof=$2
manifest=$3
pin=$4
suffix=$5
shift 5
client="$sdk/bin/pipelang$suffix"
project="$proof/installed-consumer"
model="$sdk/share/pipelang-model"
mkdir -p "$project/src"
cp workflows/tls.stream/assets/handoff/InstalledProvider.pipe "$project/src/"
"$client" package init InstalledProvider --project-root "$project" --author PipeLang \
    --license Apache-2.0 --repository https://example.org/provider
jq '.sdk_imports = {libraries: ["PipeLang.Native", "PipeLang.Networking", "PipeLang.Tls"]}' \
    "$project/pipelang.json" > "$project/inputs"
mv "$project/inputs" "$project/pipelang.json"
"$client" package update --project-root "$project"
"$client" package bind-host --project-root "$project"
jq -n '{protocol:"pipelang.application.v1", executable:"provider-test", assets:[]}' \
    > "$project/application.json"

dependency="$proof/provider/production.json"
cp "$manifest" "$dependency"
build=("$client" build --project-root "$project" --cache "$proof/application-cache" --offline
    --project-entry InstalledProvider.pipe --entry NativeProof.InstalledProvider.Run
    --stage application.json --process-entry --sdk-prefix "$sdk" --sdk-manifest "$model/sdk-manifest.json"
    --sdk-manifest-sha256 "$pin" "$@")
stage() {
    local selected=$1 destination=$2 digest
    digest=$(sha256sum - < "$selected" | cut -d' ' -f1)
    "${build[@]}" --native-dependencies "$selected" --native-dependencies-sha256 "$digest" \
        --output "$destination"
}

# A correctly pinned dependency for a different architecture cannot publish.
wrong="$proof/provider/other-architecture.json"
jq '.target |= (if endswith("-x64") then sub("-x64$"; "-arm64") else sub("-arm64$"; "-x64") end)' \
    "$dependency" > "$wrong"
if stage "$wrong" "$proof/rejected" > "$proof/target-rejection" 2>&1; then
    echo 'Admitted the wrong native provider target' >&2
    exit 1
fi
grep -F 'native dependency manifest target mismatch' "$proof/target-rejection"
test ! -e "$proof/rejected"
stage "$dependency" "$proof/staged"
mv "$proof/staged" "$proof/relocated"
(cd "$proof/relocated" && sha256sum --check --strict SHA256SUMS)
cd "$proof/credentials"
for admission in valid trust key valid; do
    "$proof/relocated/provider-test$suffix" "$admission"
done
