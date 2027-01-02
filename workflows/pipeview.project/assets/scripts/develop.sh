#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
scripts=$(dirname "$(realpath "$0")")
output=${PIPEVIEW_OUTPUT:?Set PIPEVIEW_OUTPUT to a fresh directory}
/bin/bash "$scripts/export.sh" "${PIPEVIEW_PROJECT:?}" "${PIPEVIEW_SDK:?}" \
    "${PIPEVIEW_CONTROLS:?}" "${PIPEVIEW_INPUTS:?}" "${PIPEVIEW_FORMS:?}" "$output"
cmake -S "$output/portable" -B "$output/native" -DCMAKE_BUILD_TYPE=Release \
    -DPIPEVIEW_RENDER_PROBE="$PWD/tests/native-values/Rendering.cpp"
cmake --build "$output/native" --parallel 2
ctest --test-dir "$output/native" --output-on-failure
cmake --build "$output/native" --target stage-package
