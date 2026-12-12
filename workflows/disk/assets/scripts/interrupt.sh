#!/usr/bin/env bash
# Interrupt an actual compile after configuration, leaving a partial build.
set -eu
proof=$1
shift
status=0
timeout 0.05 "$@" || status=$?
if [[ $status == 124 ]]; then
    touch "$proof/interrupted.marker"
fi
exit "$status"
