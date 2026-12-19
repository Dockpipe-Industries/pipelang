#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=${PIPELANG_JSON_OWNER_SDK:?}
digest=${PIPELANG_JSON_OWNER_SDK_SHA256:?}
proof=${PIPELANG_JSON_OWNER_PROOF:?}
runner=${PIPELANG_NATIVE_RUNNER:?}
runner_digest=${PIPELANG_NATIVE_RUNNER_SHA256:?}
llc=${PIPELANG_JSON_OWNER_LLC:?}
root=${PIPELANG_JSON_OWNER_SOURCE:-$PWD}
mode=${1:-}
if [[ $mode != --inside && $mode != --inside-internal ]]; then
    next_mode=--inside
    if [[ $mode == --internal ]]; then
        next_mode=--inside-internal
    fi
    printf '%s  %s\n' "$runner_digest" "$runner" | sha256sum --check --status
    printf '%s  %s\n' "$digest" "$sdk/share/pipelang-model/sdk-manifest.json" | sha256sum --check --status
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 600 -- \
        /usr/bin/env PIPELANG_JSON_OWNER_SDK="$sdk" PIPELANG_JSON_OWNER_SDK_SHA256="$digest" \
        PIPELANG_JSON_OWNER_PROOF="$proof" PIPELANG_NATIVE_RUNNER="$runner" \
        PIPELANG_NATIVE_RUNNER_SHA256="$runner_digest" PIPELANG_JSON_OWNER_LLC="$llc" \
        PIPELANG_JSON_OWNER_LEGACY_SDK="${PIPELANG_JSON_OWNER_LEGACY_SDK:-}" \
        PIPELANG_JSON_OWNER_LEGACY_SHA256="${PIPELANG_JSON_OWNER_LEGACY_SHA256:-}" \
        PIPELANG_JSON_OWNER_SOURCE="$root" /bin/bash "$root/workflows/test/assets/scripts/json-owner.sh" "$next_mode"
fi
archive="$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a"
if [[ $mode == --inside-internal ]]; then
    mkdir "$proof/temp"
    "$runner" unit --output "$proof/runtime-configure" --estate "$proof" --timeout 180 -- \
        /usr/bin/cmake -S "$root/sdk/pipeview/model" -B "$proof/runtime" -DCMAKE_BUILD_TYPE=Release \
        -DPIPELANG_BUILD_NATIVE_OBJECT_PROOF=ON -DPIPELANG_BUILD_SDK_TOOL_TESTS=OFF \
        -DPIPELANG_BUILD_CLASS_INHERITANCE_TESTS=OFF > "$proof/runtime-configure.log" 2>&1 || {
            cat "$proof/runtime-configure.output"
            exit 1
        }
    "$runner" unit --output "$proof/runtime-build" --estate "$proof" --timeout 180 -- \
        /usr/bin/env TMPDIR="$proof/temp" /usr/bin/cmake --build "$proof/runtime" \
        --parallel 1 --target pipelang_native_app_runtime > "$proof/runtime-build.log" 2>&1 || {
            tail -30 "$proof/runtime-build.output"
            exit 1
        }
    archive="$proof/runtime/libpipelang_native_app_runtime.a"
fi
"$runner" unit --output "$proof/consumer" --estate "$proof" --timeout 150 -- \
    /usr/bin/env PIPELANG_JSON_OWNER_LEGACY_SDK="${PIPELANG_JSON_OWNER_LEGACY_SDK:-}" \
    PIPELANG_JSON_OWNER_LEGACY_SHA256="${PIPELANG_JSON_OWNER_LEGACY_SHA256:-}" \
    /bin/bash "$root/workflows/native.x11/assets/scripts/verify-json-owner.sh" \
    "$sdk" /usr/bin/c++ "$proof/consumer" "$llc" "$archive" > "$proof/consumer.log" 2>&1 || {
        cat "$proof/consumer.output"
        exit 1
    }
cat "$proof/consumer.output"
