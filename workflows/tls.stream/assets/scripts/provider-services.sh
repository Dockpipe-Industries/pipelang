#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
scripts=$(cd "$(dirname "$0")" && pwd -P)
source "$scripts/binding-tools.sh"
inputs=(--argjson prior '[]')
if [[ $# == 1 ]]; then
    inputs=(--slurpfile prior "$1")
    test -s "$1"
elif [[ $# != 0 ]]; then
    echo "Expected at most one original provider manifest" >&2
    exit 2
fi
jq -e "${inputs[@]}" --slurpfile platform "$scripts/../../../../tooling/packages/platform.json" \
    -f "$scripts/provider-services.jq"
