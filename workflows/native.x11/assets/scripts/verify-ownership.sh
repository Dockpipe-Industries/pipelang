#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
proof=$3
assets=$(cd "$(dirname "$0")/.." && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
work="$proof/results"
mkdir "$work"

source "$assets/scripts/lease-compiler.sh"
/bin/bash "$assets/scripts/verify-scalar-method.sh" "$sdk" "$cxx" "$work/scalar-method"
/bin/bash "$assets/scripts/verify-owner.sh" "$sdk" "$cxx" "$work/owner"
/bin/bash "$assets/scripts/verify-session.sh" "$sdk" "$cxx" "$work/session"
/bin/bash "$assets/scripts/verify-factory.sh" "$sdk" "$cxx" "$work/factory"

source "$assets/scripts/verify-output-handle.sh"
/bin/bash "$assets/scripts/verify-checked-function.sh" "$sdk" "$cxx" "$work/checked-function" \
    "${4:-}" "${5:-}" "${6:-}"
