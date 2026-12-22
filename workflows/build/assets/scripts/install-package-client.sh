#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
repo=$1
sdk=$2
case "$(uname -m)" in
    x86_64) target=linux-x64 ;;
    aarch64) target=linux-arm64 ;;
    *) echo 'Unsupported Linux package client architecture' >&2; exit 1 ;;
esac
model="$sdk/share/pipelang-model"
runtime="$model/native-application"
stage=$(mktemp -d "${TMPDIR:-/tmp}/pipelang-client.XXXXXXXX")
trap 'rm -rf "$stage"' EXIT
printf '%s\n' "$3" > "$stage/compiler"
bash "$repo/workflows/native.debug/assets/scripts/stage-runtime-sdk.sh" \
    "$runtime/pipelang-objectc" "$runtime/libpipelang_native_app_runtime.a" \
    "$stage/link" "$stage/compiler" "$sdk/bin/pipelang-sdk-tool"

# Resolve the shipped library through the same pinned SDK contract as consumers.
manifest="$model/sdk-manifest.json"
digest=$(sha256sum "$manifest" | cut -d' ' -f1)
project="$repo/tooling/packages/client"
jq --arg digest "$digest" '.libraries += [{sdk_library: "PipeLang.Packages"}]
    | .libraries[].sdk_manifest_sha256 = $digest' \
    "$repo/tooling/packages/libraries.json" > "$stage/libraries.json"

"$sdk/bin/pipelang" build --project-root "$project" --project-entry Entry.pipe \
    --resource-budget "$project/compiler-budget.json" \
    --entry PackageTool.App.Run --source-libraries "$stage/libraries.json" \
    --sdk-prefix "$sdk" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" \
    --target "$target" --profile release --llc "$(command -v llc)" --linker /usr/bin/ld \
    --link-sdk "$stage/link" --link-sdk-sha256 "$(cat "$stage/link/link-sdk.sha256")" \
    --output "$stage/pipelang-packages"
install -m 0755 "$stage/pipelang-packages" "$runtime/pipelang-packages"
