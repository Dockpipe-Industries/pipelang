#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
assets=$(cd "$(dirname "$0")/../retained-slots" && pwd -P)
mkdir -p "$work"
for level in 0 2; do
    "$cxx" -std=c++20 -O"$level" -Wall -Wextra -Wpedantic -Werror -pthread \
        -I"$sdk/include" -I"$assets" "$assets/TemporaryXlibMacroControl.cpp" -o "$work/macros-$level"
    env -i "$work/macros-$level"
done
printf 'Retained-slot SDK preserves prior Xlib Success/Status macros.\n'
