#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

directory=$1
role=$2
package=$3
neighbour=$4
mode=$5
package_digest=c23abcfbaa392e555e9de03cdc63056026147db9b886b838ba88f7a60b1ea236

test "$PWD" = "$directory"
test "$(stat -c '%a' .)" = 700
test "$(stat -c '%a' ..)" = 700
test ! -e state
printf '%s' "$role" > state
if [[ "$role" == runtime ]]; then
    cp "$package" fixture-package.tar.gz
    printf '%s  %s\n' "$package_digest" fixture-package.tar.gz | sha256sum --check --status
else
    test "$(cat ../runtime/state)" = runtime
    test ! -e fixture-package.tar.gz
    ln -s "$neighbour" outside
    if [[ "$mode" == assertion-failure || "$mode" == cleanup-failure ]]; then
        printf '%s' unexpected > state
    fi
    if [[ "$mode" == cleanup-failure ]]; then
        leaf=depth
        for ((depth = 0; depth < 24; ++depth)); do
            leaf="$leaf/depth"
        done
        mkdir -p "$leaf"
    fi
fi
printf '%s' "$role"
