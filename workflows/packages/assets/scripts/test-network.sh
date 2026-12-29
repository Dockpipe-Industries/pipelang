#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
source workflows/packages/assets/scripts/independent-target.sh
select_independent_target "$(uname -sm)" "${PIPELANG_INDEPENDENT_ARCH:-$(uname -m)}"
sdk=$1
consumer=$2
proof=$3
assets="$PWD/workflows/packages/assets"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
digest=$(sha256sum < "$manifest" | cut -d' ' -f1)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT

compile_test() {
    local project=$1 entry=$2 method=$3 budget=$4 provider=$5
    "$sdk/bin/pipelang" build --project-root "${6:-$assets/$project}" --project-entry "$entry" \
        --target-capabilities native,host,filesystem,network,synchronization,process \
        --entry "$method" --resource-budget "$budget" --source-libraries "$scratch/$project.json" \
        --sdk-prefix "$sdk" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" \
        --target "$target" --profile release --llc /usr/bin/llc --linker "$(command -v ld.lld)" \
        --link-sdk "$consumer/link" --link-sdk-sha256 "$(cat "$consumer/link/link-sdk.sha256")" \
        --native-dependencies "$provider" --native-dependencies-sha256 "$(sha256sum < "$provider" | cut -d' ' -f1)" \
        --output "$scratch/$project"
}

jq --arg digest "$digest" '.libraries += [{sdk_library:"PipeLang.Networking"}, {sdk_library:"PipeLang.Tls"}]
    | .libraries[].sdk_manifest_sha256 = $digest' "$consumer/libraries.json" > "$scratch/peer.json"
cp "$proof/openssl-native.json" "$scratch/tls.json"
cp "$proof/provider/"lib{pipelang_tls_native,pipelang_tls,pipelang_tls_byte_streams,pipelang_byte_streams,ssl,crypto}.a "$scratch/"
compile_test peer Peer.pipe RegistryTests.Peer.Run "$PWD/tooling/packages/client/compiler-budget.json" \
    "$scratch/tls.json"

jq --arg digest "$digest" '.libraries[].sdk_manifest_sha256 = $digest' \
    "$assets/operator/libraries.json" > "$scratch/operator.json"
# Build only the environment and scratch-directory provider needed by the operator.
/usr/bin/c++ -std=c++20 -O2 -DPIPELANG_TRANSFER_PROVIDER -I"$sdk/include" -c modules/platform/native-binding/Platform.cpp -o "$scratch/Platform.o"
/usr/bin/ar rcs "$scratch/libPlatform.a" "$scratch/Platform.o"
jq --arg target "$target" --arg digest "$(sha256sum < "$scratch/libPlatform.a" | cut -d' ' -f1)" '.target = $target | .archives[0].sha256 = $digest' \
    "$assets/operator/platform-linux-x64.json" | bash workflows/tls.stream/assets/scripts/provider-services.sh > "$scratch/platform.json"
compile_test operator Workflow.pipe PackageWorkflow.Workflow.Run "$assets/operator/compiler-budget.json" \
    "$scratch/platform.json"

for role in test-cache test-admission test; do
    PIPELANG_APPLICATION_STEPS=33554432 "$consumer/operator" "$role"
done

DOCKPIPE_STEP_CWD="$PWD" PACKAGE_TEST_CLI="$sdk/bin/pipelang" PACKAGE_TEST_PEER="$scratch/peer" \
    PACKAGE_TEST_PROJECT="$consumer" PIPELANG_APPLICATION_STEPS=33554432 "$scratch/operator" network

mkdir -p "$scratch/cancellation/src"
cp "$PWD/tooling/packages/client/src/"*.pipe "$assets/Cancel.pipe" "$scratch/cancellation/src/"
jq --arg digest "$digest" '.libraries += [{sdk_library:"PipeLang.Applications",sdk_manifest_sha256:$digest}]' \
    "$scratch/peer.json" > "$scratch/cancel.json"
# Cancellation reaches the installed host provider for tool discovery as well as the TLS peer.
runtime="$sdk/share/pipelang-model/native-application"
cp "$runtime/libpipelang_platform.a" "$scratch/"
jq -es '.[0] as $tls | .[1] as $platform |
    if $tls.target != $platform.target or $tls.abi != $platform.abi then
        error("incompatible TLS and platform providers")
    elif ($tls.operation_capabilities | type) != "array" or ($platform.operation_capabilities | type) != "array" then
        error("missing provider capability table")
    else $tls end |
    .archives += $platform.archives |
    .operation_capabilities += $platform.operation_capabilities |
    .cleanup_operations = ((.cleanup_operations // []) + $platform.cleanup_operations | unique)' \
    "$scratch/tls.json" "$runtime/platform.json" > "$scratch/merged-provider.json"
services=workflows/tls.stream/assets/scripts/provider-services.sh
bash "$services" "$scratch/merged-provider.json" \
    < "$scratch/merged-provider.json" > "$scratch/cancel-provider.json"

# Repin the candidate input to the service checker. The policy must still
# reject a weakened operation from either half of the combined provider.
for operation in tls_connect resolve_ipv4; do
    jq --arg name "$operation" '(.operation_capabilities[] | select(.operation == $name).requires) = []' \
        "$scratch/merged-provider.json" > "$scratch/weakened.json"
    if bash "$services" "$scratch/weakened.json" < "$scratch/weakened.json" \
        > "$scratch/rejected.json" 2> "$scratch/$operation.log"; then
        echo "Accepted weakened service requirements for $operation" >&2
        exit 1
    fi
    grep -F 'conflicting native service declaration' "$scratch/$operation.log"
    test ! -s "$scratch/rejected.json"
done
compile_test cancel Cancel.pipe PackageTool.Cancel.Run "$PWD/tooling/packages/client/compiler-budget.json" \
    "$scratch/cancel-provider.json" "$scratch/cancellation"
test "$("$scratch/cancel" --cancel-body-after-ms=1000)" = 0
if compgen -G '/dev/shm/pipelang-upload.*' > /dev/null; then
    echo "Publisher left private transfer state after cancellation" >&2
    exit 1
fi
