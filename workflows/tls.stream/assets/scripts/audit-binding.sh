#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
trace=$1
shift
case "$(uname -s)" in
    MINGW*|MSYS*) export MSYS2_ARG_CONV_EXCL='/CN=' ;;
esac
# Capture only the binding and its inputs. Never trace credential generation
# or application traffic. The caller checks and seals this command log.
if ! /bin/bash -x "$@" 2> "$trace"; then
    tail -n 35 "$trace" >&2
    exit 1
fi
