#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
assets=$(cd "$(dirname "$0")/.." && pwd -P)
proof=${1:?Supply a new absolute output directory}
mkdir "$proof"
cd "$proof"
echo '.section .vectors_data,"a",@progbits' > vectors.s
count=0
while read -r -a fields; do
    test "${#fields[@]}" = 16
    for index in "${!fields[@]}"; do
        value=${fields[index]}
        if ((index > 1 && index % 2 == 0)); then
            [[ $value =~ ^0[0-6]$ ]]
        else
            [[ $value =~ ^[0-9a-f]{16}$ ]]
        fi
        for ((offset = ${#value} - 2; offset >= 0; offset -= 2)); do
            printf '.byte 0x%s\n' "${value:offset:2}"
        done
    done >> vectors.s
    {
        printf '    {0x%sULL, 0x%sULL, {' "${fields[0]}" "${fields[1]}"
        for ((index = 2; index < 16; index += 2)); do
            printf '{0x%s, 0x%sULL}, ' "${fields[index]}" "${fields[index + 1]}"
        done
        echo '}},'
    } >> vectors.inc
    count=$((count + 1))
done < "$assets/checked.txt"
test "$count" = 48
