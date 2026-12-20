#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
repo=$1
sdk=$2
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
# Stage zero uses only SDK libraries. A distribution links the previously
# resolved, reviewed package sources and provider without running a resolver.
project="$repo/tooling/packages/client"
extra=()
linker=/usr/bin/ld

compile_client() {
    "$sdk/bin/pipelang" build --project-root "$project" --project-entry Entry.pipe \
        --resource-budget "$repo/tooling/packages/client/compiler-budget.json" \
        --entry PackageTool.App.Run --source-libraries "$stage/libraries.json" \
        --sdk-prefix "$sdk" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" \
        --target linux-x64 --profile release --llc "$(command -v llc)" --linker "$linker" \
        --link-sdk "$stage/link" --link-sdk-sha256 "$(cat "$stage/link/link-sdk.sha256")" \
        "${extra[@]}" --output "$1"
}

archive=${PIPELANG_PACKAGE_ARCHIVE:-}
source_directory=${PIPELANG_PACKAGE_SOURCE_DIRECTORY:-}
archive_lock=linux-x64.sha256
if [[ -n $source_directory ]]; then
    [[ $source_directory == /* && -z $archive ]] || exit 1
    archive="$source_directory/sources.tar"
    archive_lock=linux-x64-sources.sha256
fi
if [[ -n $archive && ${PIPELANG_PACKAGE_BOOTSTRAP_ONLY:-0} == 1 ]]; then
    echo "Choose the offline bundle or the bootstrap-only client" >&2
    exit 1
fi
if [[ -n $archive || ${PIPELANG_PACKAGE_BOOTSTRAP_ONLY:-0} == 1 ]]; then
    jq --arg digest "$digest" '.libraries += [{sdk_library: "PipeLang.Packages"}]
        | .libraries[].sdk_manifest_sha256 = $digest' \
        "$repo/tooling/packages/libraries.json" > "$stage/libraries.json"
fi
if [[ -n $archive ]]; then
    project="$repo/tooling/packages/inputs"
    compile_client "$stage/restore"
    mkdir "$stage/inputs"
    "$stage/restore" "$archive" "$project/$archive_lock" "$stage/inputs"
    if [[ -n $source_directory ]]; then
        (cd "$repo" && bash workflows/tls.stream/assets/scripts/package-provider.sh \
            "$sdk" "$stage/inputs" "$source_directory/openssl.tar.gz")
    fi
    PIPELANG_PACKAGE_REFERENCES="$stage/inputs/resolved.json"
    PIPELANG_PACKAGE_PROVIDER="$stage/inputs/provider/transfer-native.json"
    PIPELANG_PACKAGE_REFERENCES_SHA256=$(sha256sum < "$PIPELANG_PACKAGE_REFERENCES" | cut -d' ' -f1)
    PIPELANG_PACKAGE_PROVIDER_SHA256=$(sha256sum < "$PIPELANG_PACKAGE_PROVIDER" | cut -d' ' -f1)
    project="$repo/tooling/packages/client"
fi
if [[ ${PIPELANG_PACKAGE_BOOTSTRAP_ONLY:-0} == 1 ]]; then
    project="$repo/tooling/packages/bootstrap"
else
    references=${PIPELANG_PACKAGE_REFERENCES:?supply reviewed offline package references}
    expected=${PIPELANG_PACKAGE_REFERENCES_SHA256:?supply the reference inventory digest}
    provider=${PIPELANG_PACKAGE_PROVIDER:?supply the native transfer descriptor}
    provider_digest=${PIPELANG_PACKAGE_PROVIDER_SHA256:?supply the transfer descriptor digest}
    [[ $references == /* && $provider == /* ]]
    cp "$references" "$stage/reviewed.json"
    [[ $(sha256sum < "$stage/reviewed.json" | cut -d' ' -f1) == "$expected" ]]
    # Rebind only the SDK imports to this install. External package descriptor
    # identities and source checksums stay exactly as admitted by the prior SDK.
    jq -e --arg digest "$digest" '
        select(.protocol == "pipelang.source-library-references.v1")
        | [.libraries[] | select(.root)] as $external
        | select(($external | length) == 3)
        | .libraries = ($external + (["PipeLang.Native", "PipeLang.Processes", "PipeLang.Json",
            "PipeLang.Networking", "PipeLang.Tls", "PipeLang.Packages"]
            | map({sdk_library: ., sdk_manifest_sha256: $digest})))' \
        "$stage/reviewed.json" > "$stage/libraries.json"
    extra=(--native-dependencies "$provider" --native-dependencies-sha256 "$provider_digest")
    linker=$(command -v ld.lld)
fi
compile_client "$stage/pipelang-packages"
install -m 0755 "$stage/pipelang-packages" "$runtime/pipelang-packages"
