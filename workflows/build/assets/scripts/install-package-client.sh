#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
repo=$1
sdk=$2
case "$(uname -m)" in
    x86_64) target=linux-x64 ;;
    aarch64) target=linux-arm64 ;;
    riscv64) target=linux-rv64gc-hosted ;;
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
# Consume only the platform archive just built by this SDK, including the
# same verified digest implementation as the compiler.
install -m 0644 "$4" "$stage/libpipelang_platform.a"
jq --arg target "$target" --arg digest "$(sha256sum < "$stage/libpipelang_platform.a" | cut -d' ' -f1)" \
    '.target = $target | .archives[0].sha256 = $digest' \
    "$repo/tooling/packages/platform.json" > "$stage/platform.json"

manifest="$model/sdk-manifest.json"
digest=$(sha256sum "$manifest" | cut -d' ' -f1)
project="$repo/tooling/packages/client"
link_digest=$(<"$stage/link/link-sdk.sha256")
capabilities=$(<"$repo/tooling/packages/client-capabilities.txt")
"$runtime/pipelang-objectc" --describe-target --target "$target" \
    --target-capabilities "$capabilities" --link-sdk-sha256 "$link_digest" \
    > "$stage/package-client-target.json"
target_digest=$(sha256sum < "$stage/package-client-target.json" | cut -d' ' -f1)
# Https.Fetch delegates to curl. Process.Run exposes only the process
# requirement to the compiler, so check the transfer before linking.
if ! jq -e '.runtime.allowed_capabilities | arrays | index("network") != null' \
    "$stage/package-client-target.json" > /dev/null; then
    echo "target $target lacks capability network required by PackageTool.Https.Fetch via curl" >&2
    exit 1
fi
jq --arg digest "$digest" '.libraries += [{sdk_library: "PipeLang.Packages"}, {sdk_library: "PipeLang.Applications"}]
    | .libraries[].sdk_manifest_sha256 = $digest' \
    "$repo/tooling/packages/libraries.json" > "$stage/libraries.json"

"$sdk/bin/pipelang" build --project-root "$project" --project-entry Entry.pipe \
    --resource-budget "$project/compiler-budget.json" \
    --entry PackageTool.App.Run --source-libraries "$stage/libraries.json" \
    --native-dependencies "$stage/platform.json" \
    --native-dependencies-sha256 "$(sha256sum < "$stage/platform.json" | cut -d' ' -f1)" \
    --sdk-prefix "$sdk" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" \
    --target "$target" --profile release --llc "$(command -v llc)" --linker /usr/bin/ld \
    --link-sdk "$stage/link" --link-sdk-sha256 "$link_digest" \
    --target-description "$stage/package-client-target.json" --target-description-sha256 "$target_digest" \
    --output "$stage/pipelang-packages"
install -m 0755 "$stage/pipelang-packages" "$runtime/pipelang-packages"
install -m 0644 "$stage/libpipelang_platform.a" "$stage/platform.json" "$stage/package-client-target.json" "$runtime/"
