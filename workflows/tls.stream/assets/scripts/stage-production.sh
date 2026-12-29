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
services=workflows/tls.stream/assets/scripts/provider-services.sh
bash "$services" "$dependency" < "$dependency" > "$proof/checked-services.json"
jq -es '.[0] == .[1]' "$dependency" "$proof/checked-services.json" > /dev/null

reject_composition() {
    local name=$1 filter=$2 diagnostic=$3
    local input="$proof/$name-input.json"
    jq "$filter" "$dependency" > "$input"
    if bash "$services" "$input" < "$input" > "$proof/$name-output.json" 2> "$proof/$name-error"; then
        echo "Accepted invalid provider composition: $name" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$proof/$name-error"
    test ! -s "$proof/$name-output.json"
}

reject_composition partial 'del(.operation_capabilities[0])' 'incomplete original native service declarations'
reject_composition conflict '(.operation_capabilities[] | select(.operation == "tls_connect").requires) = []' \
    'conflicting native service declaration'
reject_composition duplicate '.archives[0].operations += ["tls_connect"] |
    .operation_capabilities += [.operation_capabilities[] | select(.operation == "tls_connect")]' \
    'duplicate native operation'
reject_composition unknown '.archives[0].operations += ["unclassified"] |
    .operation_capabilities += [{operation:"unclassified", requires:[]}]' 'unclassified native operation'

build=("$client" build --project-root "$project" --cache "$proof/application-cache" --offline
    --project-entry InstalledProvider.pipe
    --stage application.json --process-entry --sdk-prefix "$sdk" --sdk-manifest "$model/sdk-manifest.json"
    --sdk-manifest-sha256 "$pin" "$@")
stage() {
    local selected=$1 destination=$2 digest
    local capabilities=${3:-native,host,filesystem,network,synchronization}
    local entry=${4:-Run}
    digest=$(sha256sum - < "$selected" | cut -d' ' -f1)
    "${build[@]}" --native-dependencies "$selected" --native-dependencies-sha256 "$digest" \
        --entry "NativeProof.InstalledProvider.$entry" --target-capabilities "$capabilities" --output "$destination"
}

refuse() {
    local name=$1 selected=$2 expected=$3
    local output="$proof/$name-rejection"
    if stage "$selected" "$proof/rejected" "${4:-}" "${5:-Run}" > "$output" 2>&1; then
        echo "Unexpectedly staged the $name provider" >&2
        exit 1
    fi
    if ! grep -F "$expected" "$output"; then
        cat "$output" >&2
        exit 1
    fi
    test ! -e "$proof/rejected"
}

# Pin every negative fixture. A stale digest must not mask a target, ABI,
# export or object validation error.
wrong="$proof/provider/other-architecture.json"
jq '.target |= (if endswith("-x64") then sub("-x64$"; "-arm64") else sub("-arm64$"; "-x64") end)' \
    "$dependency" > "$wrong"
refuse target "$wrong" 'native dependency manifest target mismatch'

abi="$proof/provider/other-abi.json"
jq '.abi = "pipelang.native-dependency.v2"' "$dependency" > "$abi"
refuse abi "$abi" 'native dependency ABI signature mismatch'

exports="$proof/provider/missing-export.json"
jq '.archives[0].operations += ["tls_missing_export"] |
    .operation_capabilities += [{operation:"tls_missing_export", requires:[]}]' "$dependency" > "$exports"
refuse export "$exports" 'missing native dependency export in'

undeclared="$proof/provider/undeclared.json"
jq 'del(.operation_capabilities)' "$dependency" > "$undeclared"
refuse undeclared "$undeclared" 'lacks a native capability declaration'
refuse synchronization "$dependency" 'lacks capability synchronization' native,host,filesystem,network
grep -F 'native operation tls_prepare_server' "$proof/synchronization-rejection"
refuse network "$dependency" 'lacks capability network' native,host,synchronization UpgradeOnly
grep -F 'native operation tls_connect' "$proof/network-rejection"
stage "$dependency" "$proof/preparation" native,host,synchronization PrepareOnly
"$proof/preparation/provider-test$suffix"

# Rebuild only the first archive from a private copy of the binding object.
# Keep its symbol table and all signatures. Change the machine field of the
# ELF, Mach-O or COFF header without changing the declared native target.
target=$(jq -er .target "$dependency")
binding_tools "$target"
case "$target" in
    linux-x64)
        offset=18
        other_machine='\267\000'
        ;;
    linux-arm64)
        offset=18
        other_machine='\076\000'
        ;;
    macos-x64)
        offset=4
        other_machine='\014\000\000\001'
        ;;
    macos-arm64)
        offset=4
        other_machine='\007\000\000\001'
        ;;
    windows-x64)
        offset=0
        other_machine='\144\252'
        ;;
    windows-arm64)
        offset=0
        other_machine='\144\206'
        ;;
    *) exit 2 ;;
esac
object="$proof/other-machine.o"
mkdir "$proof/rejection"
archive="$proof/rejection/other-machine.a"
cp "$proof/tls-build/Dependency.o" "$object"
printf '%b' "$other_machine" | dd of="$object" bs=1 seek="$offset" conv=notrunc
"$archiver" rcs "$archive" "$object"
other_digest=$(sha256sum - < "$archive" | cut -d' ' -f1)
other="$proof/rejection/other-machine.json"
jq --arg digest "$other_digest" '.archives = [.archives[0]] | .archives[0].path = "other-machine.a" | .archives[0].sha256 = $digest' \
    "$dependency" > "$other"
refuse object "$other" "contains an object that does not match $target"

stage "$dependency" "$proof/staged"
mv "$proof/staged" "$proof/relocated"
(cd "$proof/relocated" && sha256sum --check --strict SHA256SUMS)
cd "$proof/credentials"
for admission in valid trust key valid; do
    "$proof/relocated/provider-test$suffix" "$admission"
done
