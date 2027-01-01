#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Only run inside the contained shared-runtime proof with its freshly built
# ProcessArguments fixture and the corresponding pinned link SDK.
set -euo pipefail
export LC_ALL=C

scripts=$(cd "$(dirname "$0")" && pwd -P)
bundle=$(cd "$1" && pwd -P)
link_sdk=$2
proof=$3
runtime=libpipelang_native_app_runtime.so.19
library="$bundle/$runtime"
test -f "$library"
test ! -L "$library"
cmp "$link_sdk/$runtime" "$library"
readelf -Wd "$library" > "$proof/runtime.dynamic"
grep -F "Library soname: [$runtime]" "$proof/runtime.dynamic"

case "$(uname -m)" in
    x86_64) interpreter=/lib64/ld-linux-x86-64.so.2 ;;
    aarch64) interpreter=/lib/ld-linux-aarch64.so.1 ;;
    *)
        echo 'Unsupported Linux shared-runtime proof host' >&2
        exit 1
        ;;
esac

for profile in debug release; do
    application="$bundle/app-$profile"
    test -f "$application"
    test ! -L "$application"
    readelf -Wl "$application" > "$proof/$profile.headers"
    grep -F "[Requesting program interpreter: $interpreter]" "$proof/$profile.headers"
    readelf -Wd "$application" > "$proof/$profile.dynamic"
    grep -F "Shared library: [$runtime]" "$proof/$profile.dynamic"
    grep -F 'Library runpath: [$ORIGIN]' "$proof/$profile.dynamic"

    env -i LD_DEBUG=libs "$application" '' 'two words' --source-trace '你好' \
        > "$proof/$profile.relocated.stdout" 2> "$proof/$profile.loader"
    test "$(<"$proof/$profile.relocated.stdout")" = 42
    awk -v runtime="$library" -v application="$application" \
        -f "$scripts/linux-runtime-trace.awk" "$proof/$profile.loader"
done
