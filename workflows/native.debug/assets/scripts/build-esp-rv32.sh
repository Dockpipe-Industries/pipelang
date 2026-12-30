#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
exec /bin/bash "$(dirname "$0")/build-esp-scalar.sh" "$1" "$2" "$3" rv32
