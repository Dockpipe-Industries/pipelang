#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${PIPELANG_CRYPTO_SDK_PREFIX:?Select the installed Linux x64 SDK}"
: "${PIPELANG_CRYPTO_SDK_SHA256:?Pin the installed SDK manifest}"
: "${PIPELANG_CRYPTO_RUNNER_SHA256:?Pin its qualified containment runner}"
: "${PIPELANG_CRYPTO_PROVIDER_PREFIX:?Select the installed output of workflows/crypto.build}"
: "${PIPELANG_CRYPTO_PROVIDER_SUMS_SHA256:?Pin the provider SHA256SUMS}"
: "${PIPELANG_CRYPTO_PROVIDER_RECEIPT_SHA256:?Pin the provider build receipt}"
: "${PIPELANG_CRYPTO_LINK_SDK:?Select the installed direct-native link SDK}"
: "${PIPELANG_CRYPTO_LINK_SDK_SHA256:?Pin the link SDK manifest}"
: "${PIPELANG_CRYPTO_LLC:?Select the absolute LLVM llc executable}"
: "${PIPELANG_CRYPTO_MCP_DIRECTORY:?Select the directory of canonical name.json descriptors}"
: "${PIPELANG_CRYPTO_MCP_PINS:?Select the pinned MCP descriptor inventory JSON}"
: "${PIPELANG_CRYPTO_STANDALONE_PROOF:?Select a fresh absolute proof directory}"

sdk=$PIPELANG_CRYPTO_SDK_PREFIX
runner="$sdk/bin/pipelang-contained"
provider=$PIPELANG_CRYPTO_PROVIDER_PREFIX
proof=$PIPELANG_CRYPTO_STANDALONE_PROOF
digest() { sha256sum "$1" | cut -d' ' -f1; }

[[ "$proof" == /* && "$proof/" != "$PWD/"* ]]
test "$(digest "$runner")" = "$PIPELANG_CRYPTO_RUNNER_SHA256"
selected=(/usr/bin/env)
for variable in PIPELANG_CRYPTO_SDK_PREFIX PIPELANG_CRYPTO_SDK_SHA256 PIPELANG_CRYPTO_RUNNER_SHA256 \
    PIPELANG_CRYPTO_PROVIDER_PREFIX PIPELANG_CRYPTO_PROVIDER_SUMS_SHA256 PIPELANG_CRYPTO_PROVIDER_RECEIPT_SHA256 \
    PIPELANG_CRYPTO_LINK_SDK PIPELANG_CRYPTO_LINK_SDK_SHA256 PIPELANG_CRYPTO_LLC \
    PIPELANG_CRYPTO_MCP_DIRECTORY PIPELANG_CRYPTO_MCP_PINS PIPELANG_CRYPTO_STANDALONE_PROOF; do
    selected+=("$variable=${!variable}")
done

if [[ "${1:-}" != --inside ]]; then
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 400 -- \
        "${selected[@]}" /bin/bash "$0" --inside
fi
: "${CONTAINED_JOB_SLICE:?Verified containment is required}"

if [[ "${2:-}" != --unit ]]; then
    exec "$runner" unit --output "$proof/verification" --estate "$proof" --timeout 300 -- \
        "${selected[@]}" /bin/bash "$0" --inside --unit
fi

sdk_manifest="$sdk/share/pipelang-model/sdk-manifest.json"
provider_receipt="$provider/build-receipt.json"
test "$(digest "$provider/SHA256SUMS")" = "$PIPELANG_CRYPTO_PROVIDER_SUMS_SHA256"
test "$(digest "$provider_receipt")" = "$PIPELANG_CRYPTO_PROVIDER_RECEIPT_SHA256"
(cd "$provider" && sha256sum --check SHA256SUMS)
test "$(digest "$PIPELANG_CRYPTO_MCP_PINS")" = d45e96bb05d84642bb4d3371c317b72cda7423c64aa14ca971de810df153ad15

/usr/bin/cmake -S modules/crypto-stream -B "$proof/build" \
    -DCMAKE_PREFIX_PATH="$sdk" -DCMAKE_INSTALL_PREFIX="$proof/install" \
    -DCMAKE_BUILD_TYPE=Release -DPIPELANG_CRYPTO_WITH_NATIVE_BINDING=ON \
    -DPIPELANG_CORE_MANIFEST_SHA256="$PIPELANG_CRYPTO_SDK_SHA256" \
    -DPIPELANG_CRYPTO_PROVIDER_PREFIX="$provider" \
    -DPIPELANG_CRYPTO_PROVIDER_LIBRARY_SHA256="$(digest "$provider/lib/libpipelang_crypto.a")" \
    -DPIPELANG_CRYPTO_PROVIDER_HEADER_SHA256="$(digest "$provider/include/pipelang_crypto_stream.h")" \
    -DPIPELANG_CRYPTO_PROVIDER_LOCK_SHA256="$(digest "$provider/Cargo.lock")" \
    -DPIPELANG_CRYPTO_PROVIDER_RECEIPT="$provider_receipt" \
    -DPIPELANG_CRYPTO_PROVIDER_RECEIPT_SHA256="$PIPELANG_CRYPTO_PROVIDER_RECEIPT_SHA256"
/usr/bin/cmake --build "$proof/build" --parallel 1
/usr/bin/cmake --install "$proof/build"

package="$proof/relocated"
mv "$proof/install" "$package"
package_share="$package/share/pipelang-crypto-stream"
package_manifest="$package_share/sdk-manifest.json"
package_pin=$(digest "$package_manifest")
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$package" --manifest "$package_manifest" --sha256 "$package_pin"

manifest="$package/lib/pipelang-crypto-native.json"
manifest_pin=$(digest "$manifest")
library="$package_share/standalone"
library_pin=$(digest "$library/library.json")
mkdir -p "$proof/consumer/src"
cp tests/crypto-standalone/*.pipe "$proof/consumer/src/"
cat > "$proof/libraries.json" <<REFERENCES
{
  "protocol": "pipelang.source-library-references.v1",
  "libraries": [
    {"sdk_library": "PipeLang.Native", "sdk_manifest_sha256": "$PIPELANG_CRYPTO_SDK_SHA256"},
    {"sdk_library": "PipeLang.Json", "sdk_manifest_sha256": "$PIPELANG_CRYPTO_SDK_SHA256"},
    {"root": "$library", "descriptor": "library.json", "sha256": "$library_pin"}
  ]
}
REFERENCES

build() {
    local entry=$1 output=$2
    /usr/bin/env PATH=/no-compiler "$sdk/bin/pipelang" build \
        --project-root "$proof/consumer" --project-entry Entry.pipe \
        --source-libraries "$proof/libraries.json" --entry "$entry" --profile release \
        --target linux-x64 --llc "$PIPELANG_CRYPTO_LLC" --linker /usr/bin/ld \
        --sdk-prefix "$sdk" --sdk-manifest "$sdk_manifest" --sdk-manifest-sha256 "$PIPELANG_CRYPTO_SDK_SHA256" \
        --link-sdk "$PIPELANG_CRYPTO_LINK_SDK" --link-sdk-sha256 "$PIPELANG_CRYPTO_LINK_SDK_SHA256" \
        --native-dependencies "$manifest" --native-dependencies-sha256 "$manifest_pin" --output "$output"
}

build CryptoProof.Entry.Run "$proof/contracts"
test "$("$proof/contracts")" = 0
build CryptoProof.AsyncHash.Run "$proof/async-hash"
test "$("$proof/async-hash")" = 0
build CryptoProof.AsyncHash.Cancel "$proof/async-cancel"
test "$("$proof/async-cancel" --cancel-body-after-ms=100)" = 0
build CryptoProof.Entry.Cancel "$proof/cancel"
test "$("$proof/cancel" --cancel-body-after-ms=100)" = 0
build CryptoProof.McpInventory.Run "$proof/mcp-inventory"
# Decode the published pins to bytes. The consumer performs every hash and
# comparison within the default evaluation budget.
jq -r 'to_entries[].value' "$PIPELANG_CRYPTO_MCP_PINS" | xxd -r -p > "$proof/expected-digests"
test "$("$proof/mcp-inventory" "$PIPELANG_CRYPTO_MCP_DIRECTORY" "$PIPELANG_CRYPTO_MCP_PINS" "$proof/expected-digests")" = 129

sha256sum "$sdk_manifest" "$manifest" "$package_manifest" "$library/library.json" \
    "$PIPELANG_CRYPTO_LINK_SDK/link-sdk.json" "$provider_receipt" "$PIPELANG_CRYPTO_MCP_PINS" \
    "$proof/contracts" "$proof/async-hash" "$proof/async-cancel" "$proof/cancel" "$proof/mcp-inventory" > "$proof/inputs-and-consumers.sha256"
printf '%s\n' 'Standalone SHA-256 contracts, cancellation cleanup and all 129 MCP descriptor pins passed'
