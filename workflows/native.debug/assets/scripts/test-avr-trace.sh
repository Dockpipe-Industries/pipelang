#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
scripts=$(cd "$(dirname "$0")" && pwd -P)
input=$1
symbols=$2
cpu=$3
output=$4
mkdir "$output"
cd "$output"
verify() {
    bash "$scripts/verify-avr-trace.sh" "$1" "$symbols" "$cpu"
}

verify "$input"
# Normalize the two observed trace shapes before injecting errors.
awk '/^PC:/ {count++} count <= 2 || (count == 3 && total == 3) || count == 4' \
    total="$(grep -c '^PC:' "$input")" "$input" > three.trace
verify three.trace
awk '/^PC:/ {count++} count == 2' three.trace > echo.frame
awk '/^PC:/ {count++} count < 3' three.trace > prefix
awk '/^PC:/ {count++} count == 3' three.trace > suffix
cat prefix echo.frame suffix > four.trace
verify four.trace
cat prefix echo.frame echo.frame suffix > extra.trace
sed 's/^R\[08\]:  ../R[08]:  ff/' echo.frame > changed.frame
cat prefix changed.frame suffix > changed.trace
sed 's/^SP:.*/SP:      0000/' three.trace > stack.trace
sed 's/R\[20\]:  5a/R[20]:  a5/' three.trace > marker.trace
sed '/^PC:/d' three.trace > missing.trace
for name in extra changed stack marker missing; do
    if verify "$name.trace"; then
        echo "Accepted invalid AVR trace $name" >&2
        exit 1
    fi
    echo "Rejected $cpu $name"
done
