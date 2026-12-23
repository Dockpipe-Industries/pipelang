#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Start only after the CI SDK archive has passed its independent digest check.
set -euo pipefail
source workflows/tls.stream/assets/scripts/binding-tools.sh
target=${PIPELANG_TLS_TARGET:?Select a native desktop target}
provider=${PIPELANG_TLS_PROVIDER:?Select openssl or rustls}
native=${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select a restored SDK proof}
scratch=${RUNNER_TEMP:?Select temporary storage}
suffix=
case "$(uname -s)" in
    Darwin)
        native=$(cd "$native" && pwd -P)
        scratch=$(cd "$scratch" && pwd -P)
        ;;
    MINGW*|MSYS*|CLANGARM64*)
        native=$(cygpath -u "$native")
        scratch=$(cygpath -u "$scratch")
        suffix=.exe
        compiler=$(jq -er .cxx "$native/windows-tools.json" | tr -d '\r')
        PIPELANG_TRANSFER_CXX=$(cygpath -u "$compiler")
        PIPELANG_TRANSFER_AR="$(dirname "$PIPELANG_TRANSFER_CXX")/llvm-ar.exe"
        export PIPELANG_TRANSFER_CXX PIPELANG_TRANSFER_AR
        printf 'Selected %s and %s for %s\n' "$PIPELANG_TRANSFER_CXX" "$PIPELANG_TRANSFER_AR" "$target"
        ;;
    *) echo "Unsupported installed provider host for $target" >&2; exit 2 ;;
esac
if ! binding_tools "$target"; then
    echo "Cannot qualify $target/$provider with the selected native tools" >&2
    exit 2
fi

sdk="$native/sdk"
proof="$scratch/pipelang-$target-$provider"
PIPELANG_TLS_RUNNER_SHA256=$(sha256sum - < "$sdk/bin/pipelang-contained$suffix" | cut -d' ' -f1)
PIPELANG_TLS_SDK_SHA256=$(sha256sum - < "$sdk/share/pipelang-model/sdk-manifest.json" | cut -d' ' -f1)
export PIPELANG_TLS_RUNNER_SHA256 PIPELANG_TLS_SDK_SHA256
export PIPELANG_TLS_NATIVE_FIXTURE=1 PIPELANG_TLS_STREAM_PROOF="$proof" PIPELANG_TLS_SDK_PREFIX="$sdk"
printf 'Testing %s/%s with SDK %s\n' "$target" "$provider" "$PIPELANG_TLS_SDK_SHA256"

if ! /bin/bash workflows/tls.stream/assets/scripts/handoff.sh; then
    echo "Unqualified native combination: $target/$provider" >&2
    if [[ -f "$proof/job.output" ]]; then
        tail -n 20 "$proof/job.output" >&2
    fi
    for receipt in "$proof"/units/*.json; do
        [[ -f "$receipt" && -f "${receipt%.json}.output" ]] || continue
        if ! jq -e '.outcome == "completed"' "$receipt" >/dev/null; then
            printf 'Unit %s\n' "$receipt" >&2
            tail -n 20 "${receipt%.json}.output" >&2
        fi
    done
    exit 1
fi

cat "$proof/units/refusals.output"
cat "$proof/units/production-consumer.output"
cat "$proof/units/"*.audit.json
tail -n 2 "$proof/job.output"
sha256sum "$proof/provider/"*.a "$proof/relocated/provider-test$suffix"
if [[ "$provider" == openssl ]]; then
    sha256sum "$proof/openssl-native.json" "$proof/provider/transfer-native.json"
else
    sha256sum "$proof/tls-sdk/lib/pipelang/tls-rustls/native.json"
fi
