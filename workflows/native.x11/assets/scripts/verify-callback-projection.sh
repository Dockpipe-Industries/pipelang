#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
proof=$3
llc=${6:?Select the installed LLVM compiler}
assets=$(cd "$(dirname "$0")/../callback-projection" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$proof/results"
work="$proof/results"

"$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -O2 \
    -I"$sdk/include" "$assets/TemporaryCancellationControl.cpp" -o "$work/control"
timeout 10 "$work/control"
if [[ "${7:-0}" == 1 ]]; then
    exit
fi

/bin/bash "$(dirname "$0")/verify-callback-projection-consumer.sh" "$sdk" "$cxx" "$work" "$llc"
