#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
scripts=$(cd "$(dirname "$0")" && pwd -P)
test "$#" = 6
exec bash "$scripts/build-linux-cross-runtime.sh" "$@" linux-arm64
