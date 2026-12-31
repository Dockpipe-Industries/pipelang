#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C TZ=UTC
build=$1
proof=$2
mode=$3
mkdir "$proof"
case "$mode" in
    qemu)
        emulator=${4:?Supply qemu-i386}
        sha256sum "$emulator" > "$proof/emulator.sha256"
        runner=("$emulator" -cpu pentium2)
        ;;
    x64-compat)
        test "$(uname -m)" = x86_64
        runner=()
        ;;
    *) exit 2 ;;
esac
uname -smr > "$proof/host"
printf '%s\n' "$mode" > "$proof/mode"
(cd "$build" && sha256sum --check --status artifacts.sha256)
for profile in debug release; do
    mkdir "$proof/$profile"
    cd "$proof/$profile"
    sha256sum "$build/$profile" > program.sha256
    timeout 10 "${runner[@]}" "$build/$profile" > stdout 2> stderr
    test ! -s stderr
    printf '001012220120\n' | cmp - stdout
    stat -c '%s %Y %y' clock.fixture > timestamp
    printf '0 2208988800 2040-01-01 00:00:00.123456789 +0000\n' | cmp - timestamp
    sha256sum --check --status program.sha256
    echo "$mode $profile passed"
done
