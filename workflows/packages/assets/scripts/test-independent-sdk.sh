#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
source workflows/packages/assets/scripts/independent-target.sh
select_independent_target "$(uname -sm)" "${PIPELANG_INDEPENDENT_ARCH:-$(uname -m)}"

test "$(ls -1 /sys/class/net)" = lo
if command -v pipelang || command -v dockpipe; then
    echo "Unexpected preinstalled tool" >&2
    exit 1
fi

root=$1
mkdir "$root/home"
export HOME="$root/home"
cmake -S sdk/pipeview/model -B "$root/build" -DCMAKE_BUILD_TYPE=Release -DPIPELANG_BUILD_NATIVE_OBJECT_PROOF=ON
cmake --build "$root/build" --parallel 4
cmake --install "$root/build" --prefix "$root/sdk"

sdk="$root/relocated"
mv "$root/sdk" "$sdk"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
digest=$(sha256sum < "$manifest" | cut -d' ' -f1)
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$digest"
bash workflows/release/assets/scripts/test-installed-packages.sh "$PWD" "$sdk" "$root/consumer" /usr/bin/c++ "$digest"
"$root/consumer/operator" test-lock
