#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

[[ $# == 6 ]]
matrix=$1
shift
case "$1" in
    true) expected=success ;;
    false) expected=skipped ;;
    *) exit 2 ;;
esac
shift

case "$matrix" in
    dev)
        [[ "$2" == skipped ]]
        set -- "$1" "$3" "$4"
        ;;
    full) ;;
    *) exit 2 ;;
esac

for result in "$@"; do
    if [[ "$result" != "$expected" ]]; then
        echo "Expected desktop TLS jobs to report $expected, received $result" >&2
        exit 1
    fi
done
