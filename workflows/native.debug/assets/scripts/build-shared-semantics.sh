#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

compiler=$1
llc=$2
linker=$3
link=$4
target=$5
proof=$6
assets=$(cd "$(dirname "$0")/.." && pwd -P)
link_digest=${7:?Supply the pinned link SDK digest}
if [[ ! "$link_digest" =~ ^[0-9a-f]{64}$ || $(sha256sum < "$link/link-sdk.json" | cut -d' ' -f1) != "$link_digest" ]]; then
    echo "Shared semantics link SDK digest mismatch" >&2
    exit 1
fi
description_options=()
link_options=()
suffix=""
case "$target" in
    macos-x64|macos-arm64)
        description_options=(--macos-sdk-version "${8:?Supply the SDK version}")
        link_options=("${description_options[@]}" --macos-sysroot "${9:?Supply the sysroot}" --dsymutil "${10:?Supply dsymutil}")
        ;;
    windows-x64|windows-arm64) suffix=.exe ;;
    linux-x64|linux-arm64) ;;
    *) echo "Unsupported shared semantics target: $target" >&2; exit 2 ;;
esac

mkdir "$proof"
"$compiler" --describe-target --target "$target" --target-capabilities none \
    --link-sdk-sha256 "$link_digest" "${description_options[@]}" > "$proof/target.json"
pin=$(sha256sum < "$proof/target.json" | cut -d' ' -f1)
sha256sum "$assets/SharedSemantics.pipe" "$assets/scripts/check-shared-semantics.sh" \
    "$compiler" "$llc" "$linker" "$link/link-sdk.json" "$proof/target.json" > "$proof/inputs.sha256"

for profile in debug release; do
    options=()
    if [[ "$suffix" == .exe ]]; then
        options=(--pdb "$proof/$profile.pdb")
    fi
    "$compiler" --source "$assets/SharedSemantics.pipe" --entry NativeProof.SharedSemantics.App.Run \
        --target "$target" --target-description "$proof/target.json" --target-description-sha256 "$pin" \
        --link-sdk "$link" --link-sdk-sha256 "$link_digest" --llc "$llc" --linker "$linker" \
        --executable --profile "$profile" "${link_options[@]}" "${options[@]}" --output "$proof/$profile$suffix"
done
sha256sum --check --status "$proof/inputs.sha256"
(cd "$proof" && sha256sum "debug$suffix" "release$suffix" > programs.sha256)
