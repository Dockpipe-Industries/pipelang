#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

installed_sdk=$(realpath "$1")
link_sdk=$(realpath "$2")
llc=$3
proof=$(realpath -m "$4")
assets=$(cd "$(dirname "$0")/.." && pwd -P)
manifest="$installed_sdk/share/pipelang-model/sdk-manifest.json"
digest=$(sha256sum "$manifest" | cut -d ' ' -f 1)
sdk_tool="$installed_sdk/bin/pipelang-sdk-tool"
link_digest=$(<"$link_sdk/link-sdk.sha256")

mkdir -p "$proof/project/src"
cp "$assets/RpcEnvelopeProof.pipe" "$proof/project/src/"
cp tests/json/src/RpcEnvelope.pipe "$proof/project/src/"
"$sdk_tool" verify --prefix "$installed_sdk" --manifest "$manifest" --sha256 "$digest"
"$sdk_tool" verify --prefix "$link_sdk" --manifest "$link_sdk/link-sdk.json" --sha256 "$link_digest"
jq -n --arg pin "$digest" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{sdk_library: "PipeLang.Json", sdk_manifest_sha256: $pin}]
}' > "$proof/references.json"

# Exceed the default aggregate token budget with a reachable multi-file project.
for ((part = 0; part < 86; part++)); do
    {
        printf 'module PipeLang.Json.TypedCodecTests;\npublic Record Part%s {\n' "$part"
        for ((field = 0; field < 100; field++)); do
            printf '    public int Value%s;\n' "$field"
        done
        printf '}\n'
    } > "$proof/project/src/Part$part.pipe"
done

build() {
    "$installed_sdk/bin/pipelang" build --target linux-x64 --profile release \
        --entry PipeLang.Json.TypedCodecTests.RpcEnvelopeProof.Run --project-root "$proof/project" \
        --project-entry RpcEnvelopeProof.pipe --source-libraries "$proof/references.json" \
        --sdk-prefix "$installed_sdk" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" \
        --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" --llc "$llc" --linker /usr/bin/ld \
        --output "$proof/envelope" "$@"
}

if build > "$proof/default.log" 2>&1; then
    printf 'The default profile accepted the over-budget project.\n' >&2
    exit 1
fi
grep -F 'tokens' "$proof/default.log"
test ! -e "$proof/envelope"

profile="$proof/compiler-budget.json"
printf '{"tokens":65536,"declarations":256}\n' > "$profile"
build --resource-budget "$profile"
test "$(timeout 10 "$proof/envelope")" = 42
sha256sum "$proof/envelope" > "$proof/envelope.sha256"

printf '{"unrecognized_budget":65536}\n' > "$profile"
if build --resource-budget "$profile" > "$proof/invalid.log" 2>&1; then
    printf 'The native build accepted an unknown budget field.\n' >&2
    exit 1
fi
grep -F 'unrecognized_budget' "$proof/invalid.log"
sha256sum --check "$proof/envelope.sha256"

symbol_profile="$proof/windows.pdb"
printf '{"tokens":65536}\n' > "$symbol_profile"
sha256sum "$symbol_profile" > "$proof/windows-profile.sha256"
for output in windows alternate; do
    symbol_options=()
    if [[ "$output" == alternate ]]; then
        symbol_options=(--pdb "$symbol_profile")
    fi
    if "$installed_sdk/bin/pipelang" build --target windows-x64 --profile release \
        --entry PipeLang.Json.TypedCodecTests.RpcEnvelopeProof.Run --project-root "$proof/project" \
        --project-entry RpcEnvelopeProof.pipe --resource-budget "$symbol_profile" \
        --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" --llc "$llc" --linker /usr/bin/ld \
        --output "$proof/$output.exe" "${symbol_options[@]}" > "$proof/$output.log" 2>&1; then
        printf 'The native build accepted a colliding symbol destination.\n' >&2
        exit 1
    fi
    grep -F 'native output cannot overwrite the resource budget profile' "$proof/$output.log"
    test ! -e "$proof/$output.exe"
done
sha256sum --check "$proof/windows-profile.sha256"

# Refusal precedes linking, so the collision check needs no macOS toolchain.
sysroot="$proof/macos-sdk"
mkdir -p "$sysroot/usr/lib" "$proof/macos.dSYM/Contents"
touch "$sysroot/usr/lib/libSystem.tbd" "$sysroot/usr/lib/libc++.tbd"
bundle_profile="$proof/macos.dSYM/Contents/Info.plist"
printf '{"tokens":65536}\n' > "$bundle_profile"
sha256sum "$bundle_profile" > "$proof/macos-profile.sha256"
if "$installed_sdk/bin/pipelang" build --target macos-x64 --profile release \
    --entry PipeLang.Json.TypedCodecTests.RpcEnvelopeProof.Run --project-root "$proof/project" \
    --project-entry RpcEnvelopeProof.pipe --resource-budget "$bundle_profile" \
    --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" --llc "$llc" --linker /usr/bin/ld \
    --macos-sysroot "$sysroot" --macos-sdk-version 15.5 --dsymutil /usr/bin/true \
    --output "$proof/macos" > "$proof/macos.log" 2>&1; then
    printf 'The native build accepted a budget profile inside its dSYM destination.\n' >&2
    exit 1
fi
grep -F 'native output cannot overwrite the resource budget profile' "$proof/macos.log"
test ! -e "$proof/macos"
sha256sum --check "$proof/macos-profile.sha256"
