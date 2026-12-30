#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Bypass the installer and exercise the compiler with the actual client.
set -euo pipefail
repo=${1:?Supply the source tree}
sdk=${2:?Supply the Linux x64 SDK}
pin=${3:?Supply the reviewed SDK digest}
link=${4:?Supply the matching link kit}
proof=${5:?Supply a new absolute directory}
mkdir "$proof"
cd "$proof"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
runtime="$sdk/share/pipelang-model/native-application"
compiler="$runtime/pipelang-objectc"
project="$repo/tooling/packages/client"
provider="$runtime/platform.json"
link_pin=$(jq -er '.environment.sysroot.link_sdk_sha256' "$runtime/package-client-target.json")
verify() {
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$pin"
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$link" --manifest "$link/link-sdk.json" --sha256 "$link_pin"
    cmp "$compiler" "$link/pipelang-objectc"
}
verify
jq --arg pin "$pin" '
    .libraries += [{sdk_library:"PipeLang.Packages"}, {sdk_library:"PipeLang.Applications"}]
    | .libraries[].sdk_manifest_sha256 = $pin
' "$repo/tooling/packages/libraries.json" > references.json
digest() {
    sha256sum < "$1" | cut -d' ' -f1
}
build() {
    timeout 150 "$compiler" --target linux-x64 --profile release --executable \
        --project-root "$project" --project-entry Entry.pipe --source-root src \
        --entry PackageTool.App.Run --resource-budget "$project/compiler-budget.json" \
        --source-libraries "$proof/references.json" --sdk-prefix "$sdk" \
        --sdk-manifest "$manifest" --sdk-manifest-sha256 "$pin" \
        --native-dependencies "$provider" --native-dependencies-sha256 "$(digest "$provider")" \
        --llc "$(command -v llc)" --linker /usr/bin/ld --link-sdk "$link" --link-sdk-sha256 "$link_pin" \
        --output "$proof/client" "$@"
}
build --target-description "$runtime/package-client-target.json" \
    --target-description-sha256 "$(digest "$runtime/package-client-target.json")"
cmp client "$runtime/pipelang-packages"
denied=$(tr ',' '\n' < "$repo/tooling/packages/client-capabilities.txt" | grep -Fxv network | paste -sd,)
"$compiler" --describe-target --target linux-x64 --target-capabilities "$denied" \
    --link-sdk-sha256 "$link_pin" > restricted.json
reject() {
    local log=$1 status=0
    shift
    build "$@" > "$log" 2>&1 || status=$?
    test "$status" = 1
    grep -E 'Https\.pipe:[0-9]+: target linux-x64 lacks capability network required by PackageTool\.App\.Run .*PackageTool\.Https\.Fetch' "$log"
    cmp client "$runtime/pipelang-packages"
}
reject explicit.log --target-capabilities "$denied"
reject description.log --target-description "$proof/restricted.json" --target-description-sha256 "$(digest restricted.json)"
verify
