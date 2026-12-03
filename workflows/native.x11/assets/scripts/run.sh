#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${PIPELANG_X11_SDK:?Select the installed SDK prefix}"
: "${PIPELANG_X11_SDK_SHA256:?Pin the installed SDK manifest SHA256}"
: "${PIPELANG_X11_PROOF:?Select a fresh absolute proof directory outside the checkout}"

sdk=$PIPELANG_X11_SDK
proof=$PIPELANG_X11_PROOF
cxx=${PIPELANG_CXX:-/usr/bin/c++}
runner="$sdk/bin/pipelang-contained"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
script=$(realpath "$0")

for path in "$sdk" "$proof"; do
    if [[ "$path" != /* || "$(realpath -m "$path")" != "$path" ]]; then
        printf 'Expected a canonical absolute path: %s\n' "$path" >&2
        exit 64
    fi
done
[[ "$cxx" == /* && -x "$cxx" ]]
[[ "$(uname -s)" == Linux && "$(uname -m)" == x86_64 && "$proof/" != "$PWD/"* ]]

if [[ ${1:-} != --inside ]]; then
    printf '%s  %s\n' "$PIPELANG_X11_SDK_SHA256" "$manifest" | sha256sum --check --status
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$PIPELANG_X11_SDK_SHA256"
    mkdir "$proof"
    printf '%s\n' "$PIPELANG_X11_SDK_SHA256" > "$proof/sdk-manifest.sha256"
    "$runner" job --output "$proof/job" --estate "$proof" --timeout 180 -- \
        /usr/bin/env PIPELANG_X11_SDK="$sdk" PIPELANG_X11_SDK_SHA256="$PIPELANG_X11_SDK_SHA256" \
        PIPELANG_X11_PROOF="$proof" PIPELANG_CXX="$cxx" /bin/bash "$script" --inside
    exit
fi

: "${CONTAINED_JOB_SLICE:?X11 verification requires aggregate containment}"
if ! "$runner" unit --output "$proof/x11" --estate "$proof" --timeout 150 -- \
    /bin/bash "$(dirname "$script")/verify.sh" "$sdk" "$cxx" "$proof"; then
    tail -c 8000 "$proof/x11.output" >&2
    exit 1
fi
cat "$proof/x11.output"
