#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

build=$1
prefix=$2
sdk_tool="$build/sdk-tools/pipelang-sdk-tool"
datadir=$(sed -n 's/^CMAKE_INSTALL_DATADIR:[^=]*=//p' "$build/CMakeCache.txt")
if [[ -z "$datadir" ]]; then
    datadir=$(sed -n 's/^CMAKE_INSTALL_DATAROOTDIR:[^=]*=//p' "$build/CMakeCache.txt")
fi
share="$datadir/pipelang-model"
cmake --install "$build" --prefix "$prefix" --component PipeLangSourceLibraries
install -D -m 0755 "$sdk_tool" "$prefix/bin/pipelang-sdk-tool"
"$sdk_tool" manifest --prefix "$prefix" --manifest "$prefix/$share/process-source-sdk.json" \
    --roots "$share/libraries/processes" bin/pipelang-sdk-tool
sha256sum "$prefix/$share/process-source-sdk.json" | cut -d ' ' -f 1 > "$prefix/manifest.sha256"
printf '%s\n' "$prefix/$share/process-source-sdk.json" > "$prefix/manifest.path"
