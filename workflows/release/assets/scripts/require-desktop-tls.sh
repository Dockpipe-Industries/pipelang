#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

[[ $# == 5 ]]
case "$1" in
    true) expected=success ;;
    false) expected=skipped ;;
    *) exit 2 ;;
esac
shift

for result in "$@"; do
    if [[ "$result" != "$expected" ]]; then
        echo "Expected desktop TLS jobs to report $expected, received $result" >&2
        exit 1
    fi
done
