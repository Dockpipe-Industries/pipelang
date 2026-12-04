#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
{
    for ((block = 0; block < 640; ++block)); do
        printf '\000\377\200\001%.0s' {1..4096}
    done
} | openssl dgst -sha256 -binary > "$1/stream.sha256"
