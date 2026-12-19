#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
runner="${PIPELANG_NATIVE_RUNNER:?Select an independently verified containment runner}"
expected="${PIPELANG_NATIVE_RUNNER_SHA256:?Pin the runner}"
actual=$(sha256sum "$runner" | cut -d ' ' -f 1)
test "$actual" = "$expected"
proof="${PIPELANG_BYTE_GRAPH_PROOF:?Select a fresh proof estate}"
sdk="${PIPELANG_BYTE_GRAPH_SDK:?Select the installed SDK}"
source_root="${PIPELANG_BYTE_GRAPH_SOURCE:-$PWD}"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
digest="${PIPELANG_BYTE_GRAPH_SDK_SHA256:?Pin the exact installed SDK manifest}"
if [[ -n "${PIPELANG_BYTE_GRAPH_LINK_SDK:-}" ]]; then
    : "${PIPELANG_BYTE_GRAPH_LLC:?Select the installed LLVM compiler for launcher verification}"
    : "${PIPELANG_BYTE_GRAPH_LINK_SHA256:?Pin the launcher link SDK}"
fi
if [[ "${1:-}" != --inside ]]; then
    test "$proof" = "$(realpath -m "$proof")"
    printf '%s  %s\n' "$digest" "$manifest" | sha256sum --check --status
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$digest"
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 600 -- \
        /usr/bin/env PIPELANG_NATIVE_RUNNER="$runner" PIPELANG_NATIVE_RUNNER_SHA256="$expected" \
        PIPELANG_BYTE_GRAPH_PROOF="$proof" PIPELANG_BYTE_GRAPH_SDK="$sdk" \
        PIPELANG_BYTE_GRAPH_SOURCE="$source_root" PIPELANG_BYTE_GRAPH_SDK_SHA256="$digest" \
        PIPELANG_BYTE_GRAPH_LLC="${PIPELANG_BYTE_GRAPH_LLC:-}" \
        PIPELANG_BYTE_GRAPH_LINK_SDK="${PIPELANG_BYTE_GRAPH_LINK_SDK:-}" \
        PIPELANG_BYTE_GRAPH_LINK_SHA256="${PIPELANG_BYTE_GRAPH_LINK_SHA256:-}" \
        PIPELANG_BYTE_GRAPH_INTERNAL_HEADERS="${PIPELANG_BYTE_GRAPH_INTERNAL_HEADERS:-OFF}" \
        /bin/bash "$source_root/workflows/test/assets/scripts/byte-graph.sh" --inside
fi
unit() {
    local name="$1"
    shift
    "$runner" unit --output "$proof/$name" --estate "$proof" --timeout 180 -- "$@" > "$proof/$name.log" 2>&1 || {
        tail -20 "$proof/$name.output"
        exit 1
    }
}
unit configure /usr/bin/cmake -S "$source_root/tests/byte-graph" -B "$proof/build" \
    -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG' \
    -DPIPELANG_BYTE_GRAPH_SDK="$sdk" -DPIPELANG_BYTE_GRAPH_SOURCE="$source_root" \
    -DPIPELANG_BYTE_GRAPH_INTERNAL_HEADERS="${PIPELANG_BYTE_GRAPH_INTERNAL_HEADERS:-OFF}"
unit build /usr/bin/cmake --build "$proof/build" --parallel 1
unit test /usr/bin/ctest --test-dir "$proof/build" --output-on-failure
cat "$proof/test.output"

if [[ -n "${PIPELANG_BYTE_GRAPH_LLC:-}" ]]; then
    unit hosted /bin/bash "$source_root/workflows/native.x11/assets/scripts/verify-byte-graph.sh" \
        "$sdk" /usr/bin/c++ "$proof/hosted" "$PIPELANG_BYTE_GRAPH_LLC"
fi
if [[ -n "${PIPELANG_BYTE_GRAPH_LINK_SDK:-}" ]]; then
    unit launcher /bin/bash "$source_root/workflows/native.x11/assets/scripts/verify-byte-graph-launcher.sh" \
        "$sdk" /usr/bin/c++ "$proof/launcher" "$PIPELANG_BYTE_GRAPH_LINK_SDK" \
        "$PIPELANG_BYTE_GRAPH_LINK_SHA256" "$PIPELANG_BYTE_GRAPH_LLC"
fi
