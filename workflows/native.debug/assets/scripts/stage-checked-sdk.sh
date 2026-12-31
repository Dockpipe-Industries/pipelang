#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
repo=${1:?Supply the patched source archive}
base=${2:?Supply the checked scalar SDK}
binaries=${3:?Supply the clean Linux x64 binaries}
linkBase=${4:?Supply the hosted corpus Linux x64 link SDK}
proof=${5:?Supply a fresh output directory}
mkdir "$proof"
cd "$proof"
manifest=share/pipelang-model/sdk-manifest.json
runtime=share/pipelang-model/native-application
tool="$base/bin/pipelang-sdk-tool"
digest() {
    sha256sum < "$1" | cut -c1-64
}
"$tool" verify --prefix "$base" --manifest "$base/$manifest" \
    --sha256 90f58c43e25734fc23076799aab2b4b1ad711fe5c1c241769c95e66bb7dec59c
"$tool" verify --prefix "$linkBase" --manifest "$linkBase/link-sdk.json" \
    --sha256 8c95dbd95caf259f314c6c06fde3e1099356a5f982037d836a9ec0ee14d64887
(cd "$binaries" && sha256sum --check --status binaries.sha256)
cp -a "$base" host
cp -a "$linkBase" link
install -m 0755 "$binaries/"{pipelang,pipelang-sdk-tool} host/bin/
install -m 0755 "$binaries/"{pipelang-objectc,pipelang-data} "host/$runtime/"
install -m 0755 "$binaries/pipelang-objectc" link/
cmp "host/$runtime/libpipelang_native_app_runtime.a" link/libpipelang_native_app_runtime.a
tool="$proof/host/bin/pipelang-sdk-tool"
mapfile -t linkRoots < <(jq -r '.roots[]' "$linkBase/link-sdk.json")
mapfile -t hostRoots < <(jq -r '.roots[]' "$base/$manifest")
"$tool" manifest --prefix "$proof/link" --manifest "$proof/link/link-sdk.json" --roots "${linkRoots[@]}"
digest link/link-sdk.json > link.pin
capabilities=$(<"$repo/tooling/packages/client-capabilities.txt")
"host/$runtime/pipelang-objectc" --describe-target --target linux-x64 --target-capabilities "$capabilities" \
    --link-sdk-sha256 "$(<link.pin)" > "host/$runtime/package-client-target.json"
refresh() {
    "$tool" manifest --prefix "$proof/host" --manifest "$proof/host/$manifest" --roots "${hostRoots[@]}"
    digest "host/$manifest" > host.pin
}
refresh
jq --arg pin "$(<host.pin)" '
    .libraries += [{sdk_library:"PipeLang.Packages"}, {sdk_library:"PipeLang.Applications"}]
    | .libraries[].sdk_manifest_sha256 = $pin
' "$repo/tooling/packages/libraries.json" > references.json
project="$repo/tooling/packages/client"
client="$proof/host/$runtime"
timeout 150 "$proof/host/bin/pipelang" build --project-root "$project" --project-entry Entry.pipe \
    --resource-budget "$project/compiler-budget.json" --entry PackageTool.App.Run \
    --source-libraries "$proof/references.json" --native-dependencies "$client/platform.json" \
    --native-dependencies-sha256 "$(digest "$client/platform.json")" \
    --sdk-prefix "$proof/host" --sdk-manifest "$proof/host/$manifest" --sdk-manifest-sha256 "$(<host.pin)" \
    --target linux-x64 --profile release --llc "$(command -v llc)" --linker /usr/bin/ld \
    --link-sdk "$proof/link" --link-sdk-sha256 "$(<link.pin)" \
    --target-description "$client/package-client-target.json" \
    --target-description-sha256 "$(digest "$client/package-client-target.json")" --output "$proof/client"
install -m 0755 client "$client/pipelang-packages"
refresh
mv host "Installed SDK"
sdk="$proof/Installed SDK"
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$sdk/$manifest" --sha256 "$(<host.pin)"
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$proof/link" --manifest "$proof/link/link-sdk.json" --sha256 "$(<link.pin)"
cat host.pin link.pin
