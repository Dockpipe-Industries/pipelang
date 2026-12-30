#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

compiler=$1
llc=$2
linker=$3
sdk=$4
target=$5
proof=$6
shift 6
scripts=$(cd "$(dirname "$0")" && pwd -P)
bash "$scripts/build-shared-semantics.sh" "$compiler" "$llc" "$linker" "$sdk" "$target" "$proof" \
    "$(<"$sdk/link-sdk.sha256")"
for profile in debug release; do
    bash "$scripts/check-shared-semantics.sh" capture "$target" "$proof/$profile" "$proof/$profile-runs" env -i "$@"
done
